// YaSimsim.exe - Windows window for YaSimsim: a small Win32 host for the shared HTML UI (WebView2).
// The UI (app/ui) talks to this host with chrome.webview.postMessage({id, cmd, args}); the host replies
// with {id, ok, data}. Privileged work stays in the YaSimsim service (LocalSystem, TCP 47811).
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <winhttp.h>
#include <wrl.h>
#pragma comment(lib, "winhttp.lib")
#include <string>
#include <vector>
#include "WebView2.h"

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "gdi32.lib")

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

static HWND g_hwnd;
static ComPtr<ICoreWebView2Controller> g_ctrl;
static ComPtr<ICoreWebView2> g_web;
static const int W = 672, H = 560;   // CSS px = the app card when open; the window has no frame

// ------------------------------------------------------------------ small JSON helpers
static std::wstring Esc(const std::wstring& s)
{
    std::wstring o;
    for (wchar_t c : s) {
        if (c == L'"' || c == L'\\') { o += L'\\'; o += c; }
        else if (c < 0x20) { wchar_t b[8]; swprintf_s(b, L"\\u%04x", c); o += b; }
        else o += c;
    }
    return o;
}
static std::wstring Q(const std::wstring& s) { return L"\"" + Esc(s) + L"\""; }
static std::wstring FromUtf8(const std::string& s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n); return w;
}
// tiny extractor: value of "key":"..." or "key":123 in a flat JSON object
static std::wstring Field(const std::wstring& j, const wchar_t* key)
{
    std::wstring k = std::wstring(L"\"") + key + L"\"";
    size_t p = j.find(k); if (p == std::wstring::npos) return L"";
    p = j.find(L':', p + k.size()); if (p == std::wstring::npos) return L"";
    p++; while (p < j.size() && j[p] == L' ') p++;
    if (p < j.size() && j[p] == L'"') { size_t e = j.find(L'"', p + 1); return j.substr(p + 1, e - p - 1); }
    size_t e = j.find_first_of(L",}", p); return j.substr(p, e - p);
}

// ------------------------------------------------------------------ data
static bool HttpLocal(const char* path, int* code, std::string* body)
{
    WSADATA wd; WSAStartup(MAKEWORD(2, 2), &wd);
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return false;
    DWORD to = 1500; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char*)&to, sizeof(to)); setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (char*)&to, sizeof(to));
    sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_port = htons(47811); inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    if (connect(s, (sockaddr*)&a, sizeof(a)) != 0) { closesocket(s); return false; }
    std::string req = std::string("GET ") + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
    send(s, req.c_str(), (int)req.size(), 0);
    std::string r; char buf[2048]; int n;
    while ((n = recv(s, buf, sizeof(buf), 0)) > 0) r.append(buf, n);
    closesocket(s);
    if (r.size() < 12) return false;
    *code = atoi(r.c_str() + 9);
    size_t b = r.find("\r\n\r\n"); *body = b == std::string::npos ? "" : r.substr(b + 4);
    return true;
}

static bool ProviderRegistered()
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Authentication\\Credential Providers\\{7916B95B-107E-49F3-9976-EF2E504DBD43}", 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    RegCloseKey(k); return true;
}

static std::wstring StatusJson()
{
    int code = 0; std::string body;
    bool service = HttpLocal("/ping", &code, &body) && code == 200;
    bool provider = ProviderRegistered();
    const wchar_t* detail = service && provider ? L"ok" : (!service && provider ? L"service-down" : (service ? L"provider-missing" : L"not-installed"));
    return std::wstring(L"{\"service\":") + (service ? L"true" : L"false") + L",\"provider\":" + (provider ? L"true" : L"false") +
        L",\"ready\":" + (service && provider ? L"true" : L"false") + L",\"detail\":\"" + detail + L"\"}";
}

static std::wstring DeviceJson()
{
    WCHAR name[256] = {}; DWORD n = 256; GetComputerNameExW(ComputerNameDnsHostname, name, &n);
    std::wstring lower = name; for (auto& c : lower) c = towlower(c);
    std::wstring addrs;
    ULONG sz = 16384; std::vector<BYTE> buf(sz);
    if (GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, (PIP_ADAPTER_ADDRESSES)buf.data(), &sz) == ERROR_BUFFER_OVERFLOW) {
        buf.resize(sz); GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, (PIP_ADAPTER_ADDRESSES)buf.data(), &sz);
    }
    std::wstring ts, lan;
    for (auto p = (PIP_ADAPTER_ADDRESSES)buf.data(); p; p = p->Next) {
        if (p->OperStatus != IfOperStatusUp || p->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto u = p->FirstUnicastAddress; u; u = u->Next) {
            char ip[64]; inet_ntop(AF_INET, &((sockaddr_in*)u->Address.lpSockaddr)->sin_addr, ip, sizeof(ip));
            std::string s = ip; std::wstring w = FromUtf8(s);
            std::wstring fr = p->FriendlyName;
            if (s.rfind("100.", 0) == 0 && fr.find(L"Tailscale") != std::wstring::npos) ts = w;
            else if (s.rfind("192.168.", 0) == 0 && lan.empty() && fr.find(L"vEthernet") == std::wstring::npos) lan = w;
        }
    }
    return L"{\"name\":" + Q(name) + L",\"os\":\"Windows\",\"mdns\":" + Q(lower + L".local") +
        L",\"tailscale\":" + Q(ts) + L",\"lan\":" + Q(lan) + L"}";
}

// ------------------------------------------------------------------ updates (GitHub Releases)
#define APP_VERSION L"0.1.0"
#define REPO_OWNER L"dzizozi"
#define REPO_NAME  L"yasimsim"

static bool HttpsGet(const wchar_t* host, const wchar_t* path, int* code, std::string* body)
{
    HINTERNET s = WinHttpOpen(L"YaSimsim/" APP_VERSION, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (!s) return false;
    WinHttpSetTimeouts(s, 4000, 4000, 6000, 8000);
    bool ok = false;
    HINTERNET c = WinHttpConnect(s, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path, nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE) : nullptr;
    if (r && WinHttpSendRequest(r, L"Accept: application/vnd.github+json\r\n", (DWORD)-1, nullptr, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr)) {
        DWORD st = 0, sz = sizeof(st);
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &st, &sz, nullptr);
        *code = (int)st;
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(r, &avail) && avail && body->size() < 2000000) {
            std::string chunk(avail, 0); DWORD rd = 0;
            if (!WinHttpReadData(r, &chunk[0], avail, &rd) || !rd) break;
            body->append(chunk.data(), rd);
        }
        ok = true;
    }
    if (r) WinHttpCloseHandle(r); if (c) WinHttpCloseHandle(c); WinHttpCloseHandle(s);
    return ok;
}

static std::string JStr(const std::string& j, const char* key)   // first "key":"value" (top level is enough here)
{
    std::string k = std::string("\"") + key + "\":";
    size_t p = j.find(k); if (p == std::string::npos) return "";
    p = j.find('"', p + k.size()); if (p == std::string::npos) return "";
    std::string v; for (size_t i = p + 1; i < j.size(); i++) {
        if (j[i] == '\\' && i + 1 < j.size()) { char n = j[++i]; v += n == 'n' ? '\n' : n; continue; }
        if (j[i] == '"') break; v += j[i];
    }
    return v;
}

static std::vector<int> Ver(std::wstring v)
{
    std::vector<int> out; if (!v.empty() && (v[0] == L'v' || v[0] == L'V')) v.erase(0, 1);
    size_t i = 0; while (i < v.size() && out.size() < 3) { out.push_back(_wtoi(v.c_str() + i)); i = v.find(L'.', i); if (i == std::wstring::npos) break; i++; }
    while (out.size() < 3) out.push_back(0); return out;
}

static std::wstring UpdateJson()
{
    int code = 0; std::string body;
    std::wstring path = L"/repos/" REPO_OWNER L"/" REPO_NAME L"/releases/latest";
    WCHAR testRepo[200] = {};   // test hook only: YASIMSIM_UPDATE_REPO=owner/name (API read; links still limited to our repo)
    if (GetEnvironmentVariableW(L"YASIMSIM_UPDATE_REPO", testRepo, 200)) path = std::wstring(L"/repos/") + testRepo + L"/releases/latest";
    if (!HttpsGet(L"api.github.com", path.c_str(), &code, &body))
        return L"{\"state\":\"offline\",\"current\":\"" APP_VERSION L"\"}";
    if (code == 404) return L"{\"state\":\"none\",\"current\":\"" APP_VERSION L"\"}";   // no release published yet
    if (code != 200) return L"{\"state\":\"error\",\"code\":" + std::to_wstring(code) + L",\"current\":\"" APP_VERSION L"\"}";
    std::wstring tag = FromUtf8(JStr(body, "tag_name")), url = FromUtf8(JStr(body, "html_url")), notes = FromUtf8(JStr(body, "body"));
    if (notes.size() > 600) notes = notes.substr(0, 600) + L"…";
    bool newer = Ver(tag) > Ver(APP_VERSION);
    return L"{\"state\":\"" + std::wstring(newer ? L"available" : L"latest") + L"\",\"current\":\"" APP_VERSION L"\",\"latest\":" + Q(tag) +
        L",\"url\":" + Q(url) + L",\"notes\":" + Q(notes) + L"}";
}

static void OpenTrusted(const std::wstring& url)   // only the project's own GitHub pages
{
    const std::wstring base = L"https://github.com/" REPO_OWNER L"/" REPO_NAME;
    if (url == base || url.rfind(base + L"/", 0) == 0) ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// ------------------------------------------------------------------ bridge
static void Reply(const std::wstring& id, const std::wstring& data, bool ok = true)
{
    std::wstring j = L"{\"id\":" + (id.empty() ? L"0" : id) + L",\"ok\":" + (ok ? L"true" : L"false") + L",\"data\":" + data + L"}";
    if (g_web) g_web->PostWebMessageAsJson(j.c_str());
}

static void OnMessage(const std::wstring& json)
{
    std::wstring id = Field(json, L"id"), cmd = Field(json, L"cmd");
    if (cmd == L"status") Reply(id, StatusJson());
    else if (cmd == L"device") Reply(id, DeviceJson());
    else if (cmd == L"drag") { ReleaseCapture(); SendMessageW(g_hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0); }
    else if (cmd == L"minimize") ShowWindow(g_hwnd, SW_MINIMIZE);
    else if (cmd == L"close") PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    else if (cmd == L"shape") {   // window = the visible app only (rounded rect in CSS px)
        double sc = GetDpiForWindow(g_hwnd) / 96.0;
        int x = (int)(_wtof(Field(json, L"rx").c_str()) * sc), y = (int)(_wtof(Field(json, L"ry").c_str()) * sc);
        int w = (int)(_wtof(Field(json, L"rw").c_str()) * sc), h = (int)(_wtof(Field(json, L"rh").c_str()) * sc);
        int r = (int)(_wtof(Field(json, L"rr").c_str()) * sc * 2);
        if (w > 0 && h > 0) SetWindowRgn(g_hwnd, CreateRoundRectRgn(x, y, x + w + 1, y + h + 1, r, r), TRUE);
    }
    else if (cmd == L"platform") Reply(id, L"\"windows\"");
    else if (cmd == L"version") Reply(id, L"\"" APP_VERSION L"\"");
    else if (cmd == L"pair_code" || cmd == L"devices" || cmd == L"device_set" || cmd == L"device_remove") {
        std::string id; for (wchar_t c : Field(json, L"did")) if (iswalnum(c)) id += (char)c;
        std::string path = cmd == L"pair_code" ? "/local/pair-code" : cmd == L"devices" ? "/local/devices"
            : cmd == L"device_set" ? "/local/device-set?id=" + id + "&enabled=" + (Field(json, L"enabled") == L"true" ? "1" : "0")
            : "/local/device-remove?id=" + id;
        int code = 0; std::string body;
        if (!HttpLocal(path.c_str(), &code, &body)) Reply(id.empty() ? Field(json, L"id") : Field(json, L"id"), L"{\"error\":\"service-down\"}", false);
        else if (code == 200) Reply(Field(json, L"id"), FromUtf8(body));
        else Reply(Field(json, L"id"), code == 403 ? L"{\"error\":\"not-installed-app\"}" : L"{\"error\":\"http-" + std::to_wstring(code) + L"\"}", false);
    }
    else if (cmd == L"watch_setup") {
        int code = 0; std::string body; std::wstring lg = Field(json, L"lang");
        std::string path = "/local/setup-link?lang=" + std::string(lg == L"fr" ? "fr" : (lg == L"en" ? "en" : "ar"));
        if (!HttpLocal(path.c_str(), &code, &body)) Reply(id, L"{\"error\":\"service-down\"}", false);
        else if (code == 200) Reply(id, FromUtf8(body));
        else Reply(id, code == 403 ? L"{\"error\":\"not-installed-app\"}" : (code == 409 ? L"{\"error\":\"no-token\"}" : L"{\"error\":\"http-" + std::to_wstring(code) + L"\"}"), false);
    }
    else if (cmd == L"check_update") {   // network call off the UI thread
        std::wstring* pid = new std::wstring(id);
        CreateThread(nullptr, 0, [](LPVOID p) -> DWORD {
            std::wstring* i = (std::wstring*)p; std::wstring* j = new std::wstring(UpdateJson());
            PostMessageW(g_hwnd, WM_APP + 1, (WPARAM)i, (LPARAM)j); return 0; }, pid, 0, nullptr);
    }
    else if (cmd == L"open_project") { std::wstring u = Field(json, L"url"); OpenTrusted(u.empty() ? L"https://github.com/" REPO_OWNER L"/" REPO_NAME : u); }
    else Reply(id, L"\"unknown command\"", false);
}

static std::wstring ExeDir()
{
    WCHAR p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring s = p; return s.substr(0, s.find_last_of(L'\\'));
}

static void StartWebView()
{
    WCHAR la[MAX_PATH]; SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, la);
    std::wstring data = std::wstring(la) + L"\\YaSimsim\\WebView2";
    std::wstring ui = ExeDir() + L"\\ui";
    if (GetFileAttributesW(ui.c_str()) == INVALID_FILE_ATTRIBUTES) ui = ExeDir() + L"\\..\\app\\ui";   // dev tree
    CreateCoreWebView2EnvironmentWithOptions(nullptr, data.c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([ui](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
            if (FAILED(hr)) { MessageBoxW(g_hwnd, L"WebView2 Runtime is missing.", L"YaSimsim", MB_ICONERROR); return hr; }
            env->CreateCoreWebView2Controller(g_hwnd, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                [ui](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
                    if (FAILED(hr) || !c) return hr;
                    g_ctrl = c; g_ctrl->get_CoreWebView2(&g_web);
                    RECT rc; GetClientRect(g_hwnd, &rc); g_ctrl->put_Bounds(rc);
                    ComPtr<ICoreWebView2Controller2> c2; g_ctrl.As(&c2);
                    if (c2) { COREWEBVIEW2_COLOR clear = { 0, 0, 0, 0 }; c2->put_DefaultBackgroundColor(clear); }
                    ComPtr<ICoreWebView2Settings> st; g_web->get_Settings(&st);
                    st->put_AreDefaultContextMenusEnabled(FALSE); st->put_IsStatusBarEnabled(FALSE);
                    st->put_IsZoomControlEnabled(FALSE);
#ifndef _DEBUG
                    st->put_AreDevToolsEnabled(FALSE);
#endif
                    ComPtr<ICoreWebView2_3> w3; g_web.As(&w3);
                    if (w3) w3->SetVirtualHostNameToFolderMapping(L"app.yasimsim", ui.c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY_CORS);
                    EventRegistrationToken tok;
                    g_web->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                        [](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) -> HRESULT {
                            LPWSTR s = nullptr; if (SUCCEEDED(a->get_WebMessageAsJson(&s)) && s) { OnMessage(s); CoTaskMemFree(s); }
                            return S_OK; }).Get(), &tok);
                    g_web->Navigate(L"https://app.yasimsim/index.html");
                    return S_OK; }).Get());
            return S_OK; }).Get());
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_SIZE: if (g_ctrl) { RECT rc; GetClientRect(h, &rc); g_ctrl->put_Bounds(rc); } return 0;
    case WM_APP + 1: { auto i = (std::wstring*)w; auto j = (std::wstring*)l; Reply(*i, *j); delete i; delete j; return 0; }
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR cmd, int show)
{
    HANDLE mtx = CreateMutexW(nullptr, TRUE, L"Local\\YaSimsim-ui");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = FindWindowW(L"YaSimsimWnd", nullptr);
        if (other) { ShowWindow(other, SW_RESTORE); SetForegroundWindow(other); }
        return 0;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    WNDCLASSW wc = {}; wc.lpfnWndProc = WndProc; wc.hInstance = inst; wc.lpszClassName = L"YaSimsimWnd";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.hbrBackground = nullptr;
    wc.hIcon = LoadIconW(inst, L"IDI_APP");
    RegisterClassW(&wc);
    UINT dpi = GetDpiForSystem(); int w = MulDiv(W, dpi, 96), hgt = MulDiv(H, dpi, 96);
    int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2, y = (GetSystemMetrics(SM_CYSCREEN) - hgt) / 2;
    g_hwnd = CreateWindowExW(WS_EX_APPWINDOW | WS_EX_NOREDIRECTIONBITMAP, wc.lpszClassName, L"YaSimsim", WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU,
        x, y, w, hgt, nullptr, nullptr, inst, nullptr);
    DWM_WINDOW_CORNER_PREFERENCE pref = DWMWCP_DONOTROUND;          // our own rounded region instead
    DwmSetWindowAttribute(g_hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &pref, sizeof(pref));
    COLORREF none = DWMWA_COLOR_NONE; DwmSetWindowAttribute(g_hwnd, DWMWA_BORDER_COLOR, &none, sizeof(none));
    { int rr = MulDiv(64, dpi, 96); SetWindowRgn(g_hwnd, CreateRoundRectRgn(0, 0, w + 1, hgt + 1, rr, rr), FALSE); }
    ShowWindow(g_hwnd, show); UpdateWindow(g_hwnd);
    StartWebView();
    MSG msg; while (GetMessageW(&msg, nullptr, 0, 0)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    CoUninitialize(); if (mtx) CloseHandle(mtx);
    return 0;
}
