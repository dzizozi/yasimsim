// WatchUnlock.exe - Windows service + setup tool.
//   WatchUnlock.exe service   (started by the Service Control Manager, LocalSystem)
//   WatchUnlock.exe setup     (elevated console: store the Windows password for one user)
//   WatchUnlock.exe settoken <token>  (elevated: store sha256 of the watch token)
//   WatchUnlock.exe clear     (elevated: delete stored password)
// HTTP (LAN / Tailscale only):  GET|POST /unlock  header "X-Token: <token>"  (or ?t=<token>)
//                               GET /ping
#define WIN32_NO_STATUS
#include <winsock2.h>
#include <windows.h>
#undef WIN32_NO_STATUS
#include <ntstatus.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <ntsecapi.h>
#include <bcrypt.h>
#include <sddl.h>
#include <strsafe.h>
#include <stdio.h>
#include <string>
#include <vector>
#include "common.h"
#pragma comment(lib, "iphlpapi.lib")

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "advapi32.lib")

static SERVICE_STATUS_HANDLE g_ssh = nullptr;
static SERVICE_STATUS g_ss = {};
static HANDLE g_stopEvent = nullptr;
static SOCKET g_listen = INVALID_SOCKET;
static CRITICAL_SECTION g_csRate;
static int g_failCount = 0;
static ULONGLONG g_failWindowStart = 0, g_blockedUntil = 0;

static void Log(const char* fmt, ...)
{
    char msg[1024]; va_list ap; va_start(ap, fmt); StringCchVPrintfA(msg, sizeof(msg), fmt, ap); va_end(ap);
    SYSTEMTIME st; GetLocalTime(&st);
    char line[1200];
    StringCchPrintfA(line, sizeof(line), "%04d-%02d-%02d %02d:%02d:%02d [svc] %s\r\n",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, msg);
    CreateDirectoryW(WU_DATA_DIR, nullptr);
    HANDLE h = CreateFileW(WU_DATA_DIR L"\\svc.log", FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(h, line, (DWORD)strlen(line), &w, nullptr); CloseHandle(h); }
}

// ------------------------------------------------------------ crypto / registry
static std::string Sha256Hex(const std::string& s)
{
    BYTE out[32] = {};
    BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, (PUCHAR)s.data(), (ULONG)s.size(), out, 32);
    static const char* hx = "0123456789abcdef"; std::string r;
    for (BYTE b : out) { r += hx[b >> 4]; r += hx[b & 15]; }
    return r;
}

static std::string RegGetStr(PCWSTR name)
{
    WCHAR buf[256] = {}; DWORD cb = sizeof(buf);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, WU_REG_KEY, name, RRF_RT_REG_SZ, nullptr, buf, &cb) != ERROR_SUCCESS) return "";
    char a[256] = {}; WideCharToMultiByte(CP_UTF8, 0, buf, -1, a, sizeof(a), nullptr, nullptr); return a;
}

static DWORD RegGetPort()
{
    DWORD v = 0, cb = sizeof(v);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, WU_REG_KEY, L"Port", RRF_RT_REG_DWORD, nullptr, &v, &cb) == ERROR_SUCCESS && v) return v;
    return WU_DEFAULT_PORT;
}

static bool ConstEq(const std::string& a, const std::string& b)
{
    if (a.size() != b.size()) return false;
    unsigned char d = 0; for (size_t i = 0; i < a.size(); i++) d |= (unsigned char)(a[i] ^ b[i]);
    return d == 0;
}

// ------------------------------------------------------------ talk to the credential provider
enum PipeResult { PR_OK, PR_NOT_LOCKED, PR_NOCRED, PR_ERROR };
static PipeResult SendUnlock()
{
    HANDLE h = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 3; i++) {
        h = CreateFileW(WU_PIPE_NAME, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) break;
        DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND) return PR_NOT_LOCKED;
        if (e != ERROR_PIPE_BUSY || !WaitNamedPipeW(WU_PIPE_NAME, 2000)) { Log("pipe open error %lu", e); return PR_ERROR; }
    }
    if (h == INVALID_HANDLE_VALUE) return PR_ERROR;
    DWORD w = 0; WriteFile(h, "UNLOCK\n", 7, &w, nullptr);
    char buf[32] = {}; DWORD r = 0; ReadFile(h, buf, sizeof(buf) - 1, &r, nullptr);
    CloseHandle(h);
    if (strncmp(buf, "OK", 2) == 0) return PR_OK;
    if (strncmp(buf, "NOCRED", 6) == 0) return PR_NOCRED;
    return PR_ERROR;
}

// ------------------------------------------------------------ HTTP
static bool AllowedV4(const BYTE* b)
{
    if (b[0] == 127 || b[0] == 10) return true;
    if (b[0] == 192 && b[1] == 168) return true;
    if (b[0] == 172 && b[1] >= 16 && b[1] <= 31) return true;
    if (b[0] == 100 && b[1] >= 64 && b[1] <= 127) return true;   // Tailscale CGNAT
    return false;
}

static bool IsAllowedPeer(const sockaddr_storage& ss, char* ipOut, size_t cch)
{
    if (ss.ss_family == AF_INET) {
        const sockaddr_in* a = (const sockaddr_in*)&ss;
        inet_ntop(AF_INET, &a->sin_addr, ipOut, cch);
        return AllowedV4((const BYTE*)&a->sin_addr);
    }
    if (ss.ss_family == AF_INET6) {
        const sockaddr_in6* a = (const sockaddr_in6*)&ss;
        const BYTE* b = a->sin6_addr.u.Byte;
        if (IN6_IS_ADDR_V4MAPPED(&a->sin6_addr)) { inet_ntop(AF_INET, b + 12, ipOut, cch); return AllowedV4(b + 12); }
        inet_ntop(AF_INET6, &a->sin6_addr, ipOut, cch);
        if (IN6_IS_ADDR_LOOPBACK(&a->sin6_addr)) return true;
        if ((b[0] & 0xFE) == 0xFC) return true;                // ULA (Tailscale fd7a:...)
        if (b[0] == 0xFE && (b[1] & 0xC0) == 0x80) return true; // link-local
        return false;
    }
    return false;
}

static void Reply(SOCKET s, int code, const char* status, const char* body)
{
    char hdr[512];
    StringCchPrintfA(hdr, sizeof(hdr), "HTTP/1.1 %d %s\r\nContent-Type: text/plain; charset=utf-8\r\n"
        "Content-Length: %d\r\nConnection: close\r\nCache-Control: no-store\r\n\r\n", code, status, (int)strlen(body));
    send(s, hdr, (int)strlen(hdr), 0); send(s, body, (int)strlen(body), 0);
}

static std::string HeaderValue(const std::string& req, const char* name)
{
    std::string lower = req; for (auto& c : lower) c = (char)tolower((unsigned char)c);
    std::string key = std::string("\r\n") + name + ":";
    for (auto& c : key) c = (char)tolower((unsigned char)c);
    size_t p = lower.find(key); if (p == std::string::npos) return "";
    p += key.size(); size_t e = req.find("\r\n", p); if (e == std::string::npos) e = req.size();
    std::string v = req.substr(p, e - p);
    while (!v.empty() && (v.front() == ' ' || v.front() == '\t')) v.erase(0, 1);
    while (!v.empty() && (v.back() == ' ' || v.back() == '\t')) v.pop_back();
    return v;
}

// u8 helper so the Arabic replies are plain UTF-8 bytes
#define AR(x) reinterpret_cast<const char*>(u8##x)

// ------------------------------------------------------------ Apple Watch setup (QR -> iPhone page)
#define WU_SECRET_TOKEN L"L$WatchUnlockToken"     // LSA private data: plaintext watch token (for the setup page)
#define WU_APP_EXE      L"C:\\Program Files\\WatchUnlock\\YaSimsim.exe"
#define WU_SHORTCUT     L"C:\\Program Files\\WatchUnlock\\YaSimsim.shortcut"
static CRITICAL_SECTION g_csSetup;
static std::string g_setupKey, g_setupLang = "ar"; static ULONGLONG g_setupUntil = 0;

static std::string ReadLsaUtf8(PCWSTR name)
{
    LSA_OBJECT_ATTRIBUTES oa = {}; LSA_HANDLE pol = nullptr;
    if (LsaOpenPolicy(nullptr, &oa, POLICY_GET_PRIVATE_INFORMATION, &pol) != STATUS_SUCCESS) return "";
    LSA_UNICODE_STRING key; key.Buffer = (PWSTR)name; key.Length = (USHORT)(wcslen(name) * 2); key.MaximumLength = key.Length;
    PLSA_UNICODE_STRING data = nullptr; std::string out;
    if (LsaRetrievePrivateData(pol, &key, &data) == STATUS_SUCCESS && data) {
        char a[512] = {}; WideCharToMultiByte(CP_UTF8, 0, data->Buffer, data->Length / 2, a, sizeof(a) - 1, nullptr, nullptr); out = a;
        SecureZeroMemory(data->Buffer, data->Length); LsaFreeMemory(data);
    }
    LsaClose(pol); return out;
}

static std::string RandomHex(int bytes)
{
    BYTE b[32] = {}; BCryptGenRandom(nullptr, b, bytes, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    static const char* hx = "0123456789abcdef"; std::string r;
    for (int i = 0; i < bytes; i++) { r += hx[b[i] >> 4]; r += hx[b[i] & 15]; }
    return r;
}

static std::string MdnsName()
{
    char n[256] = {}; DWORD c = sizeof(n); GetComputerNameExA(ComputerNameDnsHostname, n, &c);
    std::string s = n; for (auto& ch : s) ch = (char)tolower((unsigned char)ch); return s + ".local";
}

// The caller of /local/* must be our own app installed in Program Files (only admins can write there).
static bool CallerIsOurApp(const sockaddr_storage& peer)
{
    USHORT port = 0;
    if (peer.ss_family == AF_INET) port = ((const sockaddr_in*)&peer)->sin_port;
    else if (peer.ss_family == AF_INET6) port = ((const sockaddr_in6*)&peer)->sin6_port;
    DWORD sz = 0; GetExtendedTcpTable(nullptr, &sz, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0);
    std::vector<BYTE> buf(sz + 4096); sz = (DWORD)buf.size();
    if (GetExtendedTcpTable(buf.data(), &sz, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0) != NO_ERROR) return false;
    auto t = (PMIB_TCPTABLE_OWNER_PID)buf.data(); DWORD pid = 0;
    for (DWORD i = 0; i < t->dwNumEntries; i++)
        if ((USHORT)t->table[i].dwLocalPort == port && ntohs((USHORT)t->table[i].dwRemotePort) == RegGetPort()) { pid = t->table[i].dwOwningPid; break; }
    if (!pid) return false;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid); if (!h) return false;
    WCHAR path[MAX_PATH] = {}; DWORD n = MAX_PATH; BOOL ok = QueryFullProcessImageNameW(h, 0, path, &n); CloseHandle(h);
    return ok && _wcsicmp(path, WU_APP_EXE) == 0;
}

static bool IsLoopback(const sockaddr_storage& ss)
{
    if (ss.ss_family == AF_INET) return ((const sockaddr_in*)&ss)->sin_addr.S_un.S_un_b.s_b1 == 127;
    const sockaddr_in6* a = (const sockaddr_in6*)&ss;
    return IN6_IS_ADDR_LOOPBACK(&a->sin6_addr) || (IN6_IS_ADDR_V4MAPPED(&a->sin6_addr) && a->sin6_addr.u.Byte[12] == 127);
}

static void ReplyRaw(SOCKET s, int code, const char* status, const char* ctype, const std::string& body, const char* extra = "")
{
    char hdr[640];
    StringCchPrintfA(hdr, sizeof(hdr), "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %d\r\nConnection: close\r\nCache-Control: no-store\r\n%s\r\n",
        code, status, ctype, (int)body.size(), extra);
    send(s, hdr, (int)strlen(hdr), 0);
    size_t off = 0; while (off < body.size()) { int n = send(s, body.data() + off, (int)min(body.size() - off, (size_t)65536), 0); if (n <= 0) break; off += n; }
}

static bool SetupKeyValid(const std::string& query)
{
    size_t k = query.find("k="); if (k == std::string::npos) return false;
    std::string key = query.substr(k + 2); size_t a = key.find('&'); if (a != std::string::npos) key.resize(a);
    EnterCriticalSection(&g_csSetup);
    bool ok = !g_setupKey.empty() && GetTickCount64() < g_setupUntil && ConstEq(key, g_setupKey);
    LeaveCriticalSection(&g_csSetup);
    return ok;
}

struct SetupTexts { const char *dir, *lang, *sub, *t1, *s1, *b1, *t2, *s2, *b2, *t3, *s3a, *s3b, *again; };
static const SetupTexts kSetupAr = { "rtl", "ar", u8"ثلاث خطوات لتفتح حاسوبك بزر Action في الساعة",
    u8"ثبّت الاختصار", u8"اضغط الزر، ثم «Add Shortcut». إن فُتح تطبيق Files فاضغط على الملف. إن كان عندك اختصار YaSimsim قديم فاحذفه أولاً.", u8"ثبّت الاختصار",
    u8"فعّله لهذا الحاسوب", u8"اضغط الزر، ثم «Open» ثم «Allow» للتذكيرات. يُحفظ رمز حاسوبك في تذكير اسمه YaSimsim لتقرأه الساعة. لا تحذفه.", u8"فعّل",
    u8"اربطه بزر الساعة", u8"في الساعة افتح", u8"واختر «YaSimsim».", u8"أعد التفعيل" };
static const SetupTexts kSetupFr = { "ltr", "fr", "Trois étapes pour déverrouiller votre PC avec le bouton Action de la montre",
    "Installez le raccourci", u8"Touchez le bouton, puis « Add Shortcut ». Si Fichiers s’ouvre, touchez le fichier. Supprimez d’abord un ancien raccourci YaSimsim.", "Installer le raccourci",
    "Activez-le pour ce PC", u8"Touchez le bouton, puis « Ouvrir » et « Autoriser » pour Rappels. Le code du PC est gardé dans un rappel nommé YaSimsim que lit la montre : ne le supprimez pas.", "Activer",
    "Associez-le au bouton de la montre", "Sur la montre, ouvrez", u8"et choisissez « YaSimsim ».", u8"Réactiver" };
static const SetupTexts kSetupEn = { "ltr", "en", "Three steps to unlock your PC with the watch Action button",
    "Install the shortcut", u8"Tap the button, then “Add Shortcut”. If Files opens, tap the file. Delete any old YaSimsim shortcut first.", "Install the shortcut",
    "Activate it for this PC", u8"Tap the button, then “Open” and “Allow” for Reminders. Your PC code is kept in a reminder named YaSimsim that the watch reads: do not delete it.", "Activate",
    "Link it to the watch button", "On the watch, open", u8"and choose “YaSimsim”.", "Activate again" };

static std::string UrlEncode(const std::string& v)
{
    static const char* hx = "0123456789ABCDEF"; std::string o;
    for (unsigned char c : v) { if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c; else { o += '%'; o += hx[c >> 4]; o += hx[c & 15]; } }
    return o;
}

static std::string SetupPage(const std::string& unlockUrl, const std::string& key, const std::string& lang)
{
    const SetupTexts& x = lang == "fr" ? kSetupFr : (lang == "en" ? kSetupEn : kSetupAr);
    auto S = [](const char* p) { return std::string(reinterpret_cast<const char*>(p)); };
    std::string run = "shortcuts://run-shortcut?name=YaSimsim&input=text&text=" + UrlEncode(unlockUrl);
    std::string h = std::string("<!doctype html><html dir=\"") + x.dir + "\" lang=\"" + x.lang + R"HTML("><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>YaSimsim · Apple Watch</title><style>
*{box-sizing:border-box}
body{margin:0;font-family:-apple-system,system-ui,sans-serif;background:radial-gradient(ellipse at 30% 0%,#2f5199,#0b1630 60%,#04070f);color:#14234a;min-height:100vh;padding:22px 16px}
.card{background:#f4f6fb;border-radius:26px;padding:22px 18px;max-width:460px;margin:0 auto;box-shadow:0 20px 50px rgba(0,0,0,.45)}
h1{font-size:21px;margin:0 0 4px}.sub{color:#55607a;font-size:14px;margin-bottom:16px}
.step{display:flex;gap:12px;background:#fff;border-radius:16px;padding:14px;margin-bottom:10px;align-items:flex-start}
.n{flex:none;width:28px;height:28px;border-radius:50%;background:#eef1f8;color:#3B4FB8;font-weight:700;display:grid;place-items:center}
.t{flex:1;font-size:15px;line-height:1.5}.t small{display:block;color:#55607a;font-size:13px}
.btn{display:block;width:100%;margin-top:10px;border:0;font-family:inherit;border-radius:12px;padding:13px;font-size:16px;font-weight:700;color:#fff;text-align:center;text-decoration:none;background:linear-gradient(135deg,#6C3BEF,#3B82F6 55%,#19C9EB)}
.ok{background:#22a06b}.path{direction:ltr;unicode-bidi:isolate;font-weight:600}
</style></head><body><div class="card">
<h1>YaSimsim · Apple Watch</h1><div class="sub">)HTML" + S(x.sub) + R"HTML(</div>
<div class="step"><span class="n">1</span><div class="t"><b>)HTML" + S(x.t1) + "</b><small>" + S(x.s1) + R"HTML(</small>
<a class="btn" href="/yasimsim.shortcut?k=)HTML" + key + "\">" + S(x.b1) + R"HTML(</a></div></div>
<div class="step"><span class="n">2</span><div class="t"><b>)HTML" + S(x.t2) + "</b><small>" + S(x.s2) + R"HTML(</small>
<a class="btn" id="act" href=")HTML" + run + "\">" + S(x.b2) + R"HTML(</a></div></div>
<div class="step"><span class="n">3</span><div class="t"><b>)HTML" + S(x.t3) + "</b><small>" + S(x.s3a) + R"HTML( <span class="path">Settings › Action Button › Shortcut</span> )HTML" + S(x.s3b) + R"HTML(</small></div></div>
</div><script>
document.getElementById('act').addEventListener('click',function(){var a=this;setTimeout(function(){a.classList.add('ok');a.textContent=")HTML" + S(x.again) + R"HTML("},1500)});
</script></body></html>)HTML";
    return h;
}


// ------------------------------------------------------------ paired devices (each Mac/PC gets its own token)
//   HKLM\SOFTWARE\WatchUnlock\Devices\<id> : Name, Kind, Hash (sha256 of its token), Created, Enabled (DWORD)
//   The Apple Watch shortcut keeps the main TokenHash; WatchEnabled (DWORD, default 1) switches it.
static std::string g_pairCode; static ULONGLONG g_pairUntil = 0; static std::string g_pairFor;

static std::string JsonEsc(const std::string& v)
{
    std::string o; for (char c : v) { if (c == '"' || c == '\\') { o += '\\'; o += c; } else if ((unsigned char)c < 0x20) o += ' '; else o += c; }
    return o;
}
static std::string W2U(const std::wstring& w)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n - 1 : 0, 0); if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, nullptr, nullptr); return s;
}
static std::wstring U2W(const std::string& s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, 0); if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n); return w;
}
static DWORD RegDword(HKEY root, const std::wstring& sub, PCWSTR name, DWORD def)
{
    DWORD v = 0, cb = sizeof(v);
    return RegGetValueW(root, sub.c_str(), name, RRF_RT_REG_DWORD, nullptr, &v, &cb) == ERROR_SUCCESS ? v : def;
}
static std::wstring RegStr(const std::wstring& sub, PCWSTR name)
{
    WCHAR b[512] = {}; DWORD cb = sizeof(b);
    return RegGetValueW(HKEY_LOCAL_MACHINE, sub.c_str(), name, RRF_RT_REG_SZ, nullptr, b, &cb) == ERROR_SUCCESS ? b : L"";
}
static std::vector<std::wstring> DeviceIds()
{
    std::vector<std::wstring> ids; HKEY k;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, WU_REG_KEY L"\\Devices", 0, KEY_READ, &k) != ERROR_SUCCESS) return ids;
    WCHAR n[128]; for (DWORD i = 0;; i++) { DWORD c = 128; if (RegEnumKeyExW(k, i, n, &c, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break; ids.push_back(n); }
    RegCloseKey(k); return ids;
}
// returns "" if refused, else who: "watch" or the device id
static std::string YsTokenOwner(const std::string& token)
{
    if (token.empty()) return "";
    std::string h = Sha256Hex(token), watch = RegGetStr(L"TokenHash");
    if (!watch.empty() && ConstEq(h, watch)) return RegDword(HKEY_LOCAL_MACHINE, WU_REG_KEY, L"WatchEnabled", 1) ? "watch" : "";
    for (auto& id : DeviceIds()) {
        std::wstring sub = std::wstring(WU_REG_KEY L"\\Devices\\") + id;
        if (ConstEq(h, W2U(RegStr(sub, L"Hash")))) return RegDword(HKEY_LOCAL_MACHINE, sub, L"Enabled", 1) ? W2U(id) : "";
    }
    return "";
}
static void TouchDevice(const std::string& who)
{
    SYSTEMTIME st; GetLocalTime(&st); WCHAR t[32]; swprintf_s(t, L"%04d-%02d-%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    std::wstring sub = who == "watch" ? std::wstring(WU_REG_KEY) : std::wstring(WU_REG_KEY L"\\Devices\\") + U2W(who);
    RegSetKeyValueW(HKEY_LOCAL_MACHINE, sub.c_str(), who == "watch" ? L"WatchLastUsed" : L"LastUsed", REG_SZ, t, (DWORD)(wcslen(t) + 1) * 2);
}
static std::string DevicesJson()
{
    std::string j = "{\"watch\":{\"configured\":" + std::string(RegGetStr(L"TokenHash").empty() ? "false" : "true") +
        ",\"enabled\":" + (RegDword(HKEY_LOCAL_MACHINE, WU_REG_KEY, L"WatchEnabled", 1) ? "true" : "false") +
        ",\"last\":\"" + JsonEsc(W2U(RegStr(WU_REG_KEY, L"WatchLastUsed"))) + "\"},\"devices\":[";
    bool first = true;
    for (auto& id : DeviceIds()) {
        std::wstring sub = std::wstring(WU_REG_KEY L"\\Devices\\") + id;
        if (!first) j += ","; first = false;
        j += "{\"id\":\"" + W2U(id) + "\",\"name\":\"" + JsonEsc(W2U(RegStr(sub, L"Name"))) + "\",\"kind\":\"" + JsonEsc(W2U(RegStr(sub, L"Kind"))) +
             "\",\"created\":\"" + JsonEsc(W2U(RegStr(sub, L"Created"))) + "\",\"last\":\"" + JsonEsc(W2U(RegStr(sub, L"LastUsed"))) +
             "\",\"enabled\":" + (RegDword(HKEY_LOCAL_MACHINE, sub, L"Enabled", 1) ? "true" : "false") + "}";
    }
    return j + "]}";
}
static std::string QueryVal(const std::string& q, const char* key)
{
    std::string k = std::string(key) + "="; size_t p = 0;
    while ((p = q.find(k, p)) != std::string::npos) { if (p == 0 || q[p - 1] == '&') { std::string v = q.substr(p + k.size()); size_t a = v.find('&'); return a == std::string::npos ? v : v.substr(0, a); } p++; }
    return "";
}
static bool SafeId(const std::string& id) { if (id.empty() || id.size() > 40) return false; for (char c : id) if (!isalnum((unsigned char)c)) return false; return true; }

static DWORD WINAPI ClientThread(LPVOID p)
{
    SOCKET s = (SOCKET)(ULONG_PTR)p;
    sockaddr_storage peer = {}; int pl = sizeof(peer); getpeername(s, (sockaddr*)&peer, &pl);
    char ip[64] = "?";
    DWORD to = 5000; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char*)&to, sizeof(to));
    if (!IsAllowedPeer(peer, ip, sizeof(ip))) { Log("rejected peer %s (not private)", ip); closesocket(s); return 0; }

    std::string req; char buf[1024];
    while (req.size() < 8192 && req.find("\r\n\r\n") == std::string::npos) {
        int n = recv(s, buf, sizeof(buf), 0); if (n <= 0) break; req.append(buf, n);
    }
    size_t sp1 = req.find(' '), sp2 = sp1 == std::string::npos ? sp1 : req.find(' ', sp1 + 1);
    if (sp2 == std::string::npos) { closesocket(s); return 0; }
    std::string path = req.substr(sp1 + 1, sp2 - sp1 - 1);
    std::string query; size_t q = path.find('?'); if (q != std::string::npos) { query = path.substr(q + 1); path = path.substr(0, q); }

    if (path == "/ping") {   // name lets a Mac show which PC it found
        char n[256] = {}; DWORD c = sizeof(n); GetComputerNameExA(ComputerNameDnsHostname, n, &c);
        Reply(s, 200, "OK", (std::string("WatchUnlock OK ") + n).c_str()); closesocket(s); return 0;
    }

    // --- app-only management: pairing code, devices list, enable/disable/remove
    if (path.rfind("/local/", 0) == 0 && path != "/local/setup-link") {
        if (!IsLoopback(peer) || !CallerIsOurApp(peer)) { Log("%s refused for %s", path.c_str(), ip); Reply(s, 403, "Forbidden", "forbidden"); closesocket(s); return 0; }
        if (path == "/local/pair-code") {
            BYTE b[4]; BCryptGenRandom(nullptr, b, 4, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
            char code[8]; StringCchPrintfA(code, 8, "%06u", (unsigned)(*(UINT32*)b % 1000000));
            EnterCriticalSection(&g_csSetup); g_pairCode = code; g_pairUntil = GetTickCount64() + 300000; LeaveCriticalSection(&g_csSetup);
            ReplyRaw(s, 200, "OK", "application/json", std::string("{\"code\":\"") + code + "\",\"expires\":300}");
            Log("pair code created");
        } else if (path == "/local/devices") {
            ReplyRaw(s, 200, "OK", "application/json; charset=utf-8", DevicesJson());
        } else if (path == "/local/device-set") {
            std::string id = QueryVal(query, "id"); DWORD on = QueryVal(query, "enabled") == "1" ? 1 : 0;
            if (id == "watch") RegSetKeyValueW(HKEY_LOCAL_MACHINE, WU_REG_KEY, L"WatchEnabled", REG_DWORD, &on, sizeof(on));
            else if (SafeId(id)) RegSetKeyValueW(HKEY_LOCAL_MACHINE, (std::wstring(WU_REG_KEY L"\\Devices\\") + U2W(id)).c_str(), L"Enabled", REG_DWORD, &on, sizeof(on));
            Log("device %s enabled=%lu", id.c_str(), on);
            ReplyRaw(s, 200, "OK", "application/json; charset=utf-8", DevicesJson());
        } else if (path == "/local/device-remove") {
            std::string id = QueryVal(query, "id");
            if (SafeId(id)) RegDeleteTreeW(HKEY_LOCAL_MACHINE, (std::wstring(WU_REG_KEY L"\\Devices\\") + U2W(id)).c_str());
            Log("device %s removed", id.c_str());
            ReplyRaw(s, 200, "OK", "application/json; charset=utf-8", DevicesJson());
        } else Reply(s, 404, "Not Found", "not found");
        closesocket(s); return 0;
    }

    // --- a Mac (or PC) pairs with the 6-digit code shown in the app: gets its own token
    if (path == "/pair") {
        std::string code = HeaderValue(req, "X-Pair-Code"), name = HeaderValue(req, "X-Device-Name"), kind = HeaderValue(req, "X-Device-Kind");
        ULONGLONG now = GetTickCount64();
        EnterCriticalSection(&g_csRate); bool blocked = now < g_blockedUntil; LeaveCriticalSection(&g_csRate);
        if (blocked) { Reply(s, 429, "Too Many Requests", "blocked"); closesocket(s); return 0; }
        EnterCriticalSection(&g_csSetup);
        bool ok = !g_pairCode.empty() && now < g_pairUntil && code.size() == 6 && ConstEq(code, g_pairCode);
        if (ok) g_pairCode.clear();                          // one use only
        LeaveCriticalSection(&g_csSetup);
        if (!ok) {
            EnterCriticalSection(&g_csRate);
            if (now - g_failWindowStart > 600000) { g_failWindowStart = now; g_failCount = 0; }
            if (++g_failCount >= 5) { g_blockedUntil = now + 600000; Log("5 bad codes: blocking 10 min"); }
            LeaveCriticalSection(&g_csRate);
            Log("bad pair code from %s", ip); Sleep(800);
            ReplyRaw(s, 403, "Forbidden", "application/json", "{\"error\":\"bad-code\"}"); closesocket(s); return 0;
        }
        if (name.empty() || name.size() > 80) name = "Mac";
        std::string id = RandomHex(6), token = RandomHex(24);
        std::wstring sub = std::wstring(WU_REG_KEY L"\\Devices\\") + U2W(id), wn = U2W(name), wk = U2W(kind.empty() ? "mac" : kind.substr(0, 16));
        std::wstring wh = U2W(Sha256Hex(token));
        SYSTEMTIME st; GetLocalTime(&st); WCHAR t[32]; swprintf_s(t, L"%04d-%02d-%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
        DWORD on = 1;
        RegSetKeyValueW(HKEY_LOCAL_MACHINE, sub.c_str(), L"Name", REG_SZ, wn.c_str(), (DWORD)(wn.size() + 1) * 2);
        RegSetKeyValueW(HKEY_LOCAL_MACHINE, sub.c_str(), L"Kind", REG_SZ, wk.c_str(), (DWORD)(wk.size() + 1) * 2);
        RegSetKeyValueW(HKEY_LOCAL_MACHINE, sub.c_str(), L"Hash", REG_SZ, wh.c_str(), (DWORD)(wh.size() + 1) * 2);
        RegSetKeyValueW(HKEY_LOCAL_MACHINE, sub.c_str(), L"Created", REG_SZ, t, (DWORD)(wcslen(t) + 1) * 2);
        RegSetKeyValueW(HKEY_LOCAL_MACHINE, sub.c_str(), L"Enabled", REG_DWORD, &on, sizeof(on));
        char n[256] = {}; DWORD c = sizeof(n); GetComputerNameExA(ComputerNameDnsHostname, n, &c);
        ReplyRaw(s, 200, "OK", "application/json; charset=utf-8", "{\"token\":\"" + token + "\",\"id\":\"" + id + "\",\"name\":\"" + JsonEsc(n) + "\",\"mdns\":\"" + MdnsName() + "\"}");
        Log("paired device %s (%s) from %s", id.c_str(), name.c_str(), ip);
        closesocket(s); return 0;
    }

    // --- our app asks for a fresh 10-minute setup link (shown as a QR code)
    if (path == "/local/setup-link") {
        if (!IsLoopback(peer) || !CallerIsOurApp(peer)) { Log("setup-link refused for %s", ip); Reply(s, 403, "Forbidden", "forbidden"); closesocket(s); return 0; }
        if (ReadLsaUtf8(WU_SECRET_TOKEN).empty()) { ReplyRaw(s, 409, "Conflict", "application/json", "{\"error\":\"no-token\"}"); closesocket(s); return 0; }
        EnterCriticalSection(&g_csSetup);
        g_setupKey = RandomHex(16); g_setupUntil = GetTickCount64() + 600000;
        g_setupLang = query.find("lang=fr") != std::string::npos ? "fr" : (query.find("lang=en") != std::string::npos ? "en" : "ar");
        std::string key = g_setupKey;
        LeaveCriticalSection(&g_csSetup);
        std::string url = "http://" + MdnsName() + ":" + std::to_string(RegGetPort()) + "/setup?k=" + key;
        ReplyRaw(s, 200, "OK", "application/json", "{\"url\":\"" + url + "\",\"expires\":600}");
        Log("setup link created"); closesocket(s); return 0;
    }
    // --- iPhone: setup page and the shortcut file (valid only with the current key)
    if (path == "/setup" || path == "/yasimsim.shortcut") {
        if (!SetupKeyValid(query)) {
            ReplyRaw(s, 410, "Gone", "text/html; charset=utf-8", AR("<meta charset=utf-8><meta name=viewport content='width=device-width'><p dir=rtl style='font:18px system-ui;padding:24px'>انتهت صلاحية هذا الرمز. افتح YaSimsim على الحاسوب واعرض رمز QR جديداً.</p>"));
            closesocket(s); return 0;
        }
        if (path == "/setup") {
            std::string tok = ReadLsaUtf8(WU_SECRET_TOKEN);
            std::string k = query.substr(query.find("k=") + 2, 32);
            ReplyRaw(s, 200, "OK", "text/html; charset=utf-8", SetupPage("http://" + MdnsName() + ":" + std::to_string(RegGetPort()) + "/unlock?t=" + tok, k, g_setupLang));
            Log("setup page served to %s", ip);
        } else {
            std::string data; HANDLE f = CreateFileW(WU_SHORTCUT, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
            if (f != INVALID_HANDLE_VALUE) { DWORD sz = GetFileSize(f, nullptr); data.resize(sz); DWORD rd = 0; ReadFile(f, &data[0], sz, &rd, nullptr); CloseHandle(f); }
            if (data.empty()) Reply(s, 404, "Not Found", "shortcut file missing");
            else { ReplyRaw(s, 200, "OK", "application/octet-stream", data, "Content-Disposition: attachment; filename=\"YaSimsim.shortcut\"\r\n"); Log("shortcut served to %s", ip); }
        }
        closesocket(s); return 0;
    }
    if (path != "/unlock" && path != "/status") { Reply(s, 404, "Not Found", "not found"); closesocket(s); return 0; }

    std::string token = HeaderValue(req, "X-Token");
    if (token.empty()) { size_t t = query.find("t="); if (t != std::string::npos) { token = query.substr(t + 2); size_t a = token.find('&'); if (a != std::string::npos) token.resize(a); } }

    ULONGLONG now = GetTickCount64();
    EnterCriticalSection(&g_csRate);
    bool blocked = now < g_blockedUntil;
    LeaveCriticalSection(&g_csRate);
    if (blocked) { Log("blocked request from %s", ip); Reply(s, 429, "Too Many Requests", AR("محظور مؤقتاً بسبب محاولات خاطئة")); closesocket(s); return 0; }

    std::string who = YsTokenOwner(token);
    if (who.empty()) {
        EnterCriticalSection(&g_csRate);
        if (now - g_failWindowStart > 600000) { g_failWindowStart = now; g_failCount = 0; }
        if (++g_failCount >= 5) { g_blockedUntil = now + 600000; Log("5 bad tokens: blocking 10 min"); }
        LeaveCriticalSection(&g_csRate);
        Log("bad token from %s", ip);
        Sleep(800);
        Reply(s, 403, "Forbidden", AR("رمز غير صحيح"));
        closesocket(s); return 0;
    }

    if (path == "/status") {   // "locked" while LogonUI has our provider loaded (lock/sign-in screen)
        bool locked = WaitNamedPipeW(WU_PIPE_NAME, 1) || GetLastError() != ERROR_FILE_NOT_FOUND;
        Reply(s, 200, "OK", locked ? "locked" : "unlocked");
        closesocket(s); return 0;
    }

    PipeResult r = SendUnlock();
    Log("unlock request from %s (%s) -> %d", ip, who.c_str(), (int)r);
    if (r == PR_OK) TouchDevice(who);
    switch (r) {
    case PR_OK:         Reply(s, 200, "OK", AR("تم فتح الحاسوب")); break;
    case PR_NOT_LOCKED: Reply(s, 200, "OK", AR("الحاسوب غير مقفل")); break;
    case PR_NOCRED:     Reply(s, 500, "Error", AR("WatchUnlock غير مضبوط لهذا المستخدم")); break;
    default:            Reply(s, 500, "Error", AR("تعذر الوصول إلى شاشة القفل")); break;
    }
    closesocket(s);
    return 0;
}

static DWORD WINAPI ListenThread(LPVOID)
{
    WSADATA wd; WSAStartup(MAKEWORD(2, 2), &wd);
    g_listen = socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP);
    DWORD off = 0; setsockopt(g_listen, IPPROTO_IPV6, IPV6_V6ONLY, (char*)&off, sizeof(off));  // dual stack
    sockaddr_in6 a = {}; a.sin6_family = AF_INET6; a.sin6_port = htons((u_short)RegGetPort()); a.sin6_addr = in6addr_any;
    if (bind(g_listen, (sockaddr*)&a, sizeof(a)) != 0 || listen(g_listen, 16) != 0) {
        Log("bind/listen failed %d", WSAGetLastError()); return 1;
    }
    Log("listening on port %lu", RegGetPort());
    for (;;) {
        SOCKET c = accept(g_listen, nullptr, nullptr);
        if (c == INVALID_SOCKET) { if (WaitForSingleObject(g_stopEvent, 0) == WAIT_OBJECT_0) break; Sleep(100); continue; }
        HANDLE t = CreateThread(nullptr, 0, ClientThread, (LPVOID)(ULONG_PTR)c, 0, nullptr);
        if (t) CloseHandle(t); else closesocket(c);
    }
    return 0;
}

// ------------------------------------------------------------ service plumbing
static void SetState(DWORD st)
{
    g_ss.dwServiceType = SERVICE_WIN32_OWN_PROCESS; g_ss.dwCurrentState = st;
    g_ss.dwControlsAccepted = st == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN : 0;
    SetServiceStatus(g_ssh, &g_ss);
}
static DWORD WINAPI CtrlHandler(DWORD ctl, DWORD, LPVOID, LPVOID)
{
    if (ctl == SERVICE_CONTROL_STOP || ctl == SERVICE_CONTROL_SHUTDOWN) {
        SetState(SERVICE_STOP_PENDING); SetEvent(g_stopEvent);
        if (g_listen != INVALID_SOCKET) closesocket(g_listen);
    }
    return NO_ERROR;
}
static void WINAPI ServiceMain(DWORD, LPWSTR*)
{
    g_ssh = RegisterServiceCtrlHandlerExW(L"WatchUnlock", CtrlHandler, nullptr);
    InitializeCriticalSection(&g_csRate); InitializeCriticalSection(&g_csSetup);
    g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE t = CreateThread(nullptr, 0, ListenThread, nullptr, 0, nullptr);
    SetState(SERVICE_RUNNING);
    WaitForSingleObject(g_stopEvent, INFINITE);
    if (t) { WaitForSingleObject(t, 3000); CloseHandle(t); }
    Log("service stopped");
    SetState(SERVICE_STOPPED);
}

// ------------------------------------------------------------ setup (elevated console)
static NTSTATUS StoreSecret(PCWSTR value)
{
    LSA_OBJECT_ATTRIBUTES oa = {}; LSA_HANDLE pol = nullptr;
    NTSTATUS st = LsaOpenPolicy(nullptr, &oa, POLICY_CREATE_SECRET, &pol);
    if (st != STATUS_SUCCESS) return st;
    LSA_UNICODE_STRING key; key.Buffer = (PWSTR)WU_SECRET_CRED;
    key.Length = (USHORT)(wcslen(WU_SECRET_CRED) * 2); key.MaximumLength = key.Length;
    LSA_UNICODE_STRING data; LSA_UNICODE_STRING* pd = nullptr;
    if (value) { data.Buffer = (PWSTR)value; data.Length = (USHORT)(wcslen(value) * 2); data.MaximumLength = data.Length; pd = &data; }
    st = LsaStorePrivateData(pol, &key, pd);
    LsaClose(pol);
    return st;
}

static std::wstring ReadHidden()
{
    HANDLE hin = GetStdHandle(STD_INPUT_HANDLE); DWORD mode = 0; GetConsoleMode(hin, &mode);
    SetConsoleMode(hin, mode & ~ENABLE_ECHO_INPUT);
    WCHAR buf[256] = {}; DWORD rd = 0; ReadConsoleW(hin, buf, 255, &rd, nullptr);
    SetConsoleMode(hin, mode); wprintf(L"\n");
    std::wstring s(buf, rd); while (!s.empty() && (s.back() == L'\r' || s.back() == L'\n')) s.pop_back();
    SecureZeroMemory(buf, sizeof(buf));
    return s;
}

static int Setup(int argc, wchar_t** argv)
{
    // user: argument or the user that launched the console
    WCHAR user[256] = {}; DWORD n = ARRAYSIZE(user);
    if (argc > 2) StringCchCopyW(user, ARRAYSIZE(user), argv[2]); else GetUserNameW(user, &n);
    BYTE sidBuf[SECURITY_MAX_SID_SIZE]; DWORD cbSid = sizeof(sidBuf); WCHAR dom[256]; DWORD cchDom = ARRAYSIZE(dom); SID_NAME_USE use;
    if (!LookupAccountNameW(nullptr, user, sidBuf, &cbSid, dom, &cchDom, &use)) { wprintf(L"Unknown user %s (%lu)\n", user, GetLastError()); return 1; }
    PWSTR sidStr = nullptr; ConvertSidToStringSidW(sidBuf, &sidStr);
    wprintf(L"\n  WatchUnlock setup\n  User: %s\\%s\n  SID : %s\n\n", dom, user, sidStr);
    wprintf(L"  Enter the Windows password of this account (Microsoft account password, NOT the PIN).\n");
    wprintf(L"  It is stored encrypted in the Windows LSA secret store; nothing is shown.\n\n  Password: ");
    std::wstring pw = ReadHidden();
    wprintf(L"  Again   : ");
    std::wstring pw2 = ReadHidden();
    if (pw.empty() || pw != pw2) { wprintf(L"  The two entries differ or are empty. Nothing saved.\n"); return 2; }
    SecureZeroMemory(&pw2[0], pw2.size() * 2);

    HANDLE tok = nullptr;
    BOOL ok = LogonUserW(user, L".", pw.c_str(), LOGON32_LOGON_INTERACTIVE, LOGON32_PROVIDER_DEFAULT, &tok);
    DWORD err = ok ? 0 : GetLastError();
    if (!ok) { ok = LogonUserW(user, L".", pw.c_str(), LOGON32_LOGON_NETWORK, LOGON32_PROVIDER_DEFAULT, &tok); if (!ok) err = GetLastError(); }
    if (tok) CloseHandle(tok);
    if (ok) wprintf(L"  Password verified by Windows: OK\n");
    else {
        wprintf(L"  Windows did not confirm this password (error %lu).\n  Save it anyway? (y/N): ", err);
        WCHAR a[8] = {}; DWORD rd = 0; ReadConsoleW(GetStdHandle(STD_INPUT_HANDLE), a, 7, &rd, nullptr);
        if (a[0] != L'y' && a[0] != L'Y') { SecureZeroMemory(&pw[0], pw.size() * 2); wprintf(L"  Nothing saved.\n"); return 3; }
    }
    std::wstring secret = std::wstring(sidStr) + L"\n" + pw;
    SecureZeroMemory(&pw[0], pw.size() * 2);
    NTSTATUS st = StoreSecret(secret.c_str());
    SecureZeroMemory(&secret[0], secret.size() * 2);
    LocalFree(sidStr);
    if (st != STATUS_SUCCESS) { wprintf(L"  LsaStorePrivateData failed 0x%08X (run as administrator)\n", st); return 4; }
    wprintf(L"  Saved.\n");
    return 0;
}

static int SetToken(const wchar_t* tokW)
{
    char t[256] = {}; WideCharToMultiByte(CP_UTF8, 0, tokW, -1, t, sizeof(t), nullptr, nullptr);
    std::string h = Sha256Hex(t);
    HKEY k; if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, WU_REG_KEY, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) { wprintf(L"registry error (admin?)\n"); return 1; }
    WCHAR hw[80]; MultiByteToWideChar(CP_UTF8, 0, h.c_str(), -1, hw, 80);
    RegSetValueExW(k, L"TokenHash", 0, REG_SZ, (BYTE*)hw, (DWORD)(wcslen(hw) + 1) * 2);
    DWORD port = WU_DEFAULT_PORT; RegSetValueExW(k, L"Port", 0, REG_DWORD, (BYTE*)&port, sizeof(port));
    RegCloseKey(k);
    {   // plaintext copy for the Apple Watch setup page (LSA, SYSTEM/admin only)
        LSA_OBJECT_ATTRIBUTES oa = {}; LSA_HANDLE pol = nullptr;
        if (LsaOpenPolicy(nullptr, &oa, POLICY_CREATE_SECRET, &pol) == STATUS_SUCCESS) {
            LSA_UNICODE_STRING key; key.Buffer = (PWSTR)WU_SECRET_TOKEN; key.Length = (USHORT)(wcslen(WU_SECRET_TOKEN) * 2); key.MaximumLength = key.Length;
            LSA_UNICODE_STRING data; data.Buffer = (PWSTR)tokW; data.Length = (USHORT)(wcslen(tokW) * 2); data.MaximumLength = data.Length;
            NTSTATUS st = LsaStorePrivateData(pol, &key, &data); LsaClose(pol);
            if (st != STATUS_SUCCESS) wprintf(L"token LSA store failed 0x%08X\n", st);
        }
    }
    wprintf(L"token hash stored\n");
    return 0;
}

int wmain(int argc, wchar_t** argv)
{
    if (argc > 1 && _wcsicmp(argv[1], L"service") == 0) {
        SERVICE_TABLE_ENTRYW t[] = { { (LPWSTR)L"WatchUnlock", ServiceMain }, { nullptr, nullptr } };
        return StartServiceCtrlDispatcherW(t) ? 0 : 1;
    }
    if (argc > 1 && _wcsicmp(argv[1], L"debug") == 0) {   // console run for testing
        InitializeCriticalSection(&g_csRate); InitializeCriticalSection(&g_csSetup); g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        return (int)ListenThread(nullptr);
    }
    if (argc > 1 && _wcsicmp(argv[1], L"setup") == 0) return Setup(argc, argv);
    if (argc > 2 && _wcsicmp(argv[1], L"settoken") == 0) return SetToken(argv[2]);
    if (argc > 1 && _wcsicmp(argv[1], L"newtoken") == 0) {   // new random watch token: every old shortcut stops working
        std::string h = RandomHex(16); std::wstring w(h.begin(), h.end());
        return SetToken(w.c_str());
    }
    if (argc > 1 && _wcsicmp(argv[1], L"clear") == 0) { NTSTATUS st = StoreSecret(nullptr); wprintf(L"clear: 0x%08X\n", st); return st == 0 ? 0 : 1; }
    wprintf(L"usage: WatchUnlock.exe setup [user] | settoken <token> | clear | service\n");
    return 0;
}
