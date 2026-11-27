// WatchUnlock credential provider (loaded by LogonUI.exe as SYSTEM).
// Shows a "Apple Watch" sign-in option for ONE user. It never logs on by itself:
// only when the WatchUnlock service writes "UNLOCK" to our named pipe (after
// verifying the watch request) do we ask LogonUI to auto-submit, and then we
// pack the password stored in an LSA secret.
#define WIN32_NO_STATUS
#include <windows.h>
#undef WIN32_NO_STATUS
#include <ntstatus.h>
#define SECURITY_WIN32
#include <security.h>
#include <ntsecapi.h>
#include <credentialprovider.h>
#include <initguid.h>
#include <shlguid.h>
#include <propkey.h>
#include <shlwapi.h>
#include <sddl.h>
#include <wincred.h>
#include <strsafe.h>
#include <new>
#include "common.h"

static LONG g_cRef = 0;
static HINSTANCE g_hinst = nullptr;
static const PROPERTYKEY WU_PKEY_QualifiedUserName = INIT_PKEY_Identity_QualifiedUserName;

// ---------------------------------------------------------------- logging
static void Log(PCWSTR fmt, ...)
{
    WCHAR msg[1024]; va_list ap; va_start(ap, fmt);
    StringCchVPrintfW(msg, ARRAYSIZE(msg), fmt, ap); va_end(ap);
    SYSTEMTIME st; GetLocalTime(&st);
    WCHAR line[1200];
    StringCchPrintfW(line, ARRAYSIZE(line), L"%04d-%02d-%02d %02d:%02d:%02d [cp %lu] %s\r\n",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, GetCurrentProcessId(), msg);
    CreateDirectoryW(WU_DATA_DIR, nullptr);
    HANDLE h = CreateFileW(WU_DATA_DIR L"\\cp.log", FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    char u8[2400]; int n = WideCharToMultiByte(CP_UTF8, 0, line, -1, u8, sizeof(u8), nullptr, nullptr);
    DWORD w; if (n > 1) WriteFile(h, u8, n - 1, &w, nullptr);
    CloseHandle(h);
}

// ---------------------------------------------------------------- LSA secret
// Returns the stored "<SID>\n<password>" split in two CoTaskMem strings.
static HRESULT ReadSecret(PWSTR* ppSid, PWSTR* ppPassword)
{
    *ppSid = nullptr; if (ppPassword) *ppPassword = nullptr;
    LSA_OBJECT_ATTRIBUTES oa = {}; LSA_HANDLE pol = nullptr;
    NTSTATUS st = LsaOpenPolicy(nullptr, &oa, POLICY_GET_PRIVATE_INFORMATION, &pol);
    if (st != STATUS_SUCCESS) return HRESULT_FROM_NT(st);
    LSA_UNICODE_STRING key; key.Buffer = (PWSTR)WU_SECRET_CRED;
    key.Length = (USHORT)(wcslen(WU_SECRET_CRED) * sizeof(WCHAR)); key.MaximumLength = key.Length;
    PLSA_UNICODE_STRING data = nullptr;
    st = LsaRetrievePrivateData(pol, &key, &data);
    LsaClose(pol);
    if (st != STATUS_SUCCESS || !data) return HRESULT_FROM_NT(st);
    HRESULT hr = E_FAIL;
    size_t cch = data->Length / sizeof(WCHAR);
    PWSTR all = (PWSTR)CoTaskMemAlloc((cch + 1) * sizeof(WCHAR));
    if (all) {
        memcpy(all, data->Buffer, cch * sizeof(WCHAR)); all[cch] = 0;
        PWSTR nl = wcschr(all, L'\n');
        if (nl) {
            *nl = 0;
            hr = SHStrDupW(all, ppSid);
            if (SUCCEEDED(hr) && ppPassword) {
                hr = SHStrDupW(nl + 1, ppPassword);
                if (FAILED(hr)) { CoTaskMemFree(*ppSid); *ppSid = nullptr; }
            }
        }
        SecureZeroMemory(all, cch * sizeof(WCHAR)); CoTaskMemFree(all);
    }
    SecureZeroMemory(data->Buffer, data->Length);
    LsaFreeMemory(data);
    return hr;
}

static void FreeSecretString(PWSTR p)
{
    if (p) { SecureZeroMemory(p, wcslen(p) * sizeof(WCHAR)); CoTaskMemFree(p); }
}

// ---------------------------------------------------------------- packing helpers
static void UStrInit(PCWSTR s, UNICODE_STRING* u)
{
    size_t n = wcslen(s) * sizeof(WCHAR);
    u->Length = (USHORT)n; u->MaximumLength = (USHORT)n; u->Buffer = const_cast<PWSTR>(s);
}

static HRESULT ProtectPassword(PCWSTR pw, CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus, PWSTR* ppOut)
{
    *ppOut = nullptr;
    if (!pw || !*pw || cpus == CPUS_CREDUI) return SHStrDupW(pw ? pw : L"", ppOut);
    PWSTR copy = nullptr; HRESULT hr = SHStrDupW(pw, &copy); if (FAILED(hr)) return hr;
    DWORD cch = 0;
    CredProtectW(FALSE, copy, (DWORD)wcslen(copy) + 1, nullptr, &cch, nullptr);
    if (GetLastError() == ERROR_INSUFFICIENT_BUFFER && cch) {
        PWSTR out = (PWSTR)CoTaskMemAlloc(cch * sizeof(WCHAR));
        if (out && CredProtectW(FALSE, copy, (DWORD)wcslen(copy) + 1, out, &cch, nullptr)) { *ppOut = out; hr = S_OK; }
        else { if (out) CoTaskMemFree(out); hr = HRESULT_FROM_WIN32(GetLastError()); }
    } else hr = HRESULT_FROM_WIN32(GetLastError());
    FreeSecretString(copy);
    return hr;
}

static HRESULT PackKerb(PCWSTR domain, PCWSTR user, PCWSTR pw, CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus,
                        BYTE** ppb, DWORD* pcb)
{
    KERB_INTERACTIVE_UNLOCK_LOGON in = {};
    in.Logon.MessageType = (cpus == CPUS_UNLOCK_WORKSTATION) ? KerbWorkstationUnlockLogon : KerbInteractiveLogon;
    UStrInit(domain, &in.Logon.LogonDomainName);
    UStrInit(user, &in.Logon.UserName);
    UStrInit(pw, &in.Logon.Password);
    DWORD cb = sizeof(in) + in.Logon.LogonDomainName.Length + in.Logon.UserName.Length + in.Logon.Password.Length;
    BYTE* pb = (BYTE*)CoTaskMemAlloc(cb);
    if (!pb) return E_OUTOFMEMORY;
    ZeroMemory(pb, cb);
    KERB_INTERACTIVE_UNLOCK_LOGON* out = (KERB_INTERACTIVE_UNLOCK_LOGON*)pb;
    out->Logon.MessageType = in.Logon.MessageType;
    BYTE* p = pb + sizeof(*out);
    UNICODE_STRING* srcs[3] = { &in.Logon.LogonDomainName, &in.Logon.UserName, &in.Logon.Password };
    UNICODE_STRING* dsts[3] = { &out->Logon.LogonDomainName, &out->Logon.UserName, &out->Logon.Password };
    for (int i = 0; i < 3; i++) {
        memcpy(p, srcs[i]->Buffer, srcs[i]->Length);
        dsts[i]->Length = srcs[i]->Length; dsts[i]->MaximumLength = srcs[i]->Length;
        dsts[i]->Buffer = (PWSTR)(p - pb);              // offsets, as LSA expects
        p += srcs[i]->Length;
    }
    *ppb = pb; *pcb = cb;
    return S_OK;
}

static HRESULT NegotiatePackage(ULONG* pul)
{
    HANDLE h; NTSTATUS st = LsaConnectUntrusted(&h);
    if (st != STATUS_SUCCESS) return HRESULT_FROM_NT(st);
    LSA_STRING name; name.Buffer = (PCHAR)NEGOSSP_NAME_A;
    name.Length = (USHORT)strlen(name.Buffer); name.MaximumLength = name.Length + 1;
    ULONG pkg; st = LsaLookupAuthenticationPackage(h, &name, &pkg);
    LsaDeregisterLogonProcess(h);
    if (st != STATUS_SUCCESS) return HRESULT_FROM_NT(st);
    *pul = pkg; return S_OK;
}

// ---------------------------------------------------------------- watch logo bitmap
static HBITMAP MakeLogo()
{
    const int S = 128;
    BITMAPINFO bi = {}; bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = S; bi.bmiHeader.biHeight = -S; bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP hbm = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hbm || !bits) return hbm;
    DWORD* px = (DWORD*)bits;
    auto inRound = [](float x, float y, float x0, float y0, float x1, float y1, float r) {
        if (x < x0 || x > x1 || y < y0 || y > y1) return false;
        float cx = x < x0 + r ? x0 + r : (x > x1 - r ? x1 - r : x);
        float cy = y < y0 + r ? y0 + r : (y > y1 - r ? y1 - r : y);
        return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
    };
    for (int y = 0; y < S; y++) for (int x = 0; x < S; x++) {
        float fx = x + 0.5f, fy = y + 0.5f;
        DWORD c = 0xFF1F2A44;                                         // dark navy background
        bool strap = (fx > 44 && fx < 84) && (fy < 30 || fy > 98);
        bool caseOuter = inRound(fx, fy, 30, 26, 98, 102, 18);
        bool caseInner = inRound(fx, fy, 37, 33, 91, 95, 12);
        bool crown = inRound(fx, fy, 98, 50, 104, 66, 2);
        bool action = inRound(fx, fy, 22, 52, 30, 76, 3);               // Ultra action button
        if (strap) c = 0xFF8A93A8;
        if (caseOuter || crown) c = 0xFFFFFFFF;
        if (action) c = 0xFFFF7A1A;                                    // orange action button
        if (caseInner) c = 0xFF0B1020;
        // simple hands inside the screen
        if (caseInner && ((fx > 62 && fx < 66 && fy > 46 && fy < 66) || (fy > 62 && fy < 66 && fx > 62 && fx < 78))) c = 0xFFFFFFFF;
        px[y * S + x] = c;
    }
    return hbm;
}

// ---------------------------------------------------------------- fields
enum FIELD_ID { FI_LOGO = 0, FI_LABEL, FI_STATUS, FI_NUM };
static const CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR s_fields[FI_NUM] = {
    { FI_LOGO,   CPFT_TILE_IMAGE, (PWSTR)L"Apple Watch", CPFG_CREDENTIAL_PROVIDER_LOGO },
    { FI_LABEL,  CPFT_LARGE_TEXT, (PWSTR)L"Apple Watch", CPFG_CREDENTIAL_PROVIDER_LABEL },
    { FI_STATUS, CPFT_SMALL_TEXT, (PWSTR)L"Status", {0} },
};
static const PCWSTR s_label  = L"Apple Watch";
static const PCWSTR s_status = L"\x0627\x0636\x063A\x0637 \x0632\x0631 Action \x0641\x064A \x0627\x0644\x0633\x0627\x0639\x0629"; // اضغط زر Action في الساعة

class CProvider;

// ---------------------------------------------------------------- credential
class CCredential : public ICredentialProviderCredential2
{
public:
    CCredential(CProvider* prov, CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus, PCWSTR sid, PCWSTR qualified);
    // IUnknown
    IFACEMETHODIMP_(ULONG) AddRef() { return InterlockedIncrement(&_cRef); }
    IFACEMETHODIMP_(ULONG) Release() { LONG c = InterlockedDecrement(&_cRef); if (!c) delete this; return c; }
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv)
    {
        static const QITAB qit[] = {
            QITABENT(CCredential, ICredentialProviderCredential),
            QITABENT(CCredential, ICredentialProviderCredential2), { 0 } };
        return QISearch(this, qit, riid, ppv);
    }
    // ICredentialProviderCredential
    IFACEMETHODIMP Advise(ICredentialProviderCredentialEvents* p)
    { if (_events) _events->Release(); _events = p; if (_events) _events->AddRef(); return S_OK; }
    IFACEMETHODIMP UnAdvise() { if (_events) _events->Release(); _events = nullptr; return S_OK; }
    IFACEMETHODIMP SetSelected(BOOL* pbAutoLogon) { *pbAutoLogon = FALSE; return S_OK; }
    IFACEMETHODIMP SetDeselected() { return S_OK; }
    IFACEMETHODIMP GetFieldState(DWORD id, CREDENTIAL_PROVIDER_FIELD_STATE* pcpfs, CREDENTIAL_PROVIDER_FIELD_INTERACTIVE_STATE* pcpfis)
    {
        if (id >= FI_NUM) return E_INVALIDARG;
        *pcpfs = (id == FI_STATUS) ? CPFS_DISPLAY_IN_SELECTED_TILE : CPFS_DISPLAY_IN_BOTH;
        *pcpfis = CPFIS_NONE; return S_OK;
    }
    IFACEMETHODIMP GetStringValue(DWORD id, PWSTR* ppwsz)
    {
        if (id == FI_LABEL) return SHStrDupW(s_label, ppwsz);
        if (id == FI_STATUS) return SHStrDupW(_statusText, ppwsz);
        return E_INVALIDARG;
    }
    IFACEMETHODIMP GetBitmapValue(DWORD id, HBITMAP* phbmp)
    {
        if (id != FI_LOGO) return E_INVALIDARG;
        *phbmp = MakeLogo(); return *phbmp ? S_OK : E_FAIL;
    }
    IFACEMETHODIMP GetCheckboxValue(DWORD, BOOL*, PWSTR*) { return E_NOTIMPL; }
    IFACEMETHODIMP GetSubmitButtonValue(DWORD, DWORD*) { return E_NOTIMPL; }
    IFACEMETHODIMP GetComboBoxValueCount(DWORD, DWORD*, DWORD*) { return E_NOTIMPL; }
    IFACEMETHODIMP GetComboBoxValueAt(DWORD, DWORD, PWSTR*) { return E_NOTIMPL; }
    IFACEMETHODIMP SetStringValue(DWORD, PCWSTR) { return E_NOTIMPL; }
    IFACEMETHODIMP SetCheckboxValue(DWORD, BOOL) { return E_NOTIMPL; }
    IFACEMETHODIMP SetComboBoxSelectedValue(DWORD, DWORD) { return E_NOTIMPL; }
    IFACEMETHODIMP CommandLinkClicked(DWORD) { return E_NOTIMPL; }
    IFACEMETHODIMP GetSerialization(CREDENTIAL_PROVIDER_GET_SERIALIZATION_RESPONSE* pcpgsr,
        CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION* pcpcs, PWSTR* ppwszOptionalStatusText,
        CREDENTIAL_PROVIDER_STATUS_ICON* pcpsiOptionalStatusIcon);
    IFACEMETHODIMP ReportResult(NTSTATUS ntsStatus, NTSTATUS ntsSubstatus, PWSTR* ppwszOptionalStatusText,
        CREDENTIAL_PROVIDER_STATUS_ICON* pcpsiOptionalStatusIcon);
    // ICredentialProviderCredential2
    IFACEMETHODIMP GetUserSid(PWSTR* ppszSid) { return SHStrDupW(_sid, ppszSid); }

private:
    ~CCredential();
    LONG _cRef = 1;
    CProvider* _prov;
    CREDENTIAL_PROVIDER_USAGE_SCENARIO _cpus;
    WCHAR _sid[192] = {};
    WCHAR _qualified[512] = {};
    PCWSTR _statusText = s_status;
    ICredentialProviderCredentialEvents* _events = nullptr;
};

// ---------------------------------------------------------------- provider
class CProvider : public ICredentialProvider, public ICredentialProviderSetUserArray
{
public:
    CProvider() { InterlockedIncrement(&g_cRef); InitializeCriticalSection(&_cs); _stop = CreateEventW(nullptr, TRUE, FALSE, nullptr); }
    IFACEMETHODIMP_(ULONG) AddRef() { return InterlockedIncrement(&_cRef); }
    IFACEMETHODIMP_(ULONG) Release() { LONG c = InterlockedDecrement(&_cRef); if (!c) delete this; return c; }
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv)
    {
        static const QITAB qit[] = {
            QITABENT(CProvider, ICredentialProvider),
            QITABENT(CProvider, ICredentialProviderSetUserArray), { 0 } };
        return QISearch(this, qit, riid, ppv);
    }
    IFACEMETHODIMP SetUsageScenario(CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus, DWORD)
    {
        if (cpus == CPUS_LOGON || cpus == CPUS_UNLOCK_WORKSTATION) { _cpus = cpus; Log(L"SetUsageScenario %d", (int)cpus); return S_OK; }
        return E_NOTIMPL;
    }
    IFACEMETHODIMP SetSerialization(const CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION*) { return E_NOTIMPL; }
    IFACEMETHODIMP Advise(ICredentialProviderEvents* pcpe, UINT_PTR ctx)
    {
        EnterCriticalSection(&_cs);
        if (_events) _events->Release();
        _events = pcpe; if (_events) _events->AddRef(); _ctx = ctx;
        LeaveCriticalSection(&_cs);
        if (!_thread) { ResetEvent(_stop); AddRef(); _thread = CreateThread(nullptr, 0, PipeThread, this, 0, nullptr); if (!_thread) Release(); }
        return S_OK;
    }
    IFACEMETHODIMP UnAdvise()
    {
        StopThread();
        EnterCriticalSection(&_cs);
        if (_events) _events->Release(); _events = nullptr;
        LeaveCriticalSection(&_cs);
        return S_OK;
    }
    IFACEMETHODIMP GetFieldDescriptorCount(DWORD* pdw) { *pdw = FI_NUM; return S_OK; }
    IFACEMETHODIMP GetFieldDescriptorAt(DWORD i, CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR** pp)
    {
        *pp = nullptr; if (i >= FI_NUM) return E_INVALIDARG;
        auto* d = (CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR*)CoTaskMemAlloc(sizeof(CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR));
        if (!d) return E_OUTOFMEMORY;
        *d = s_fields[i];
        HRESULT hr = SHStrDupW(s_fields[i].pszLabel, &d->pszLabel);
        if (FAILED(hr)) { CoTaskMemFree(d); return hr; }
        *pp = d; return S_OK;
    }
    IFACEMETHODIMP GetCredentialCount(DWORD* pdwCount, DWORD* pdwDefault, BOOL* pbAutoLogonWithDefault)
    {
        *pdwCount = _cred ? 1 : 0;
        *pdwDefault = CREDENTIAL_PROVIDER_NO_DEFAULT; *pbAutoLogonWithDefault = FALSE;
        if (_cred && IsPending()) { *pdwDefault = 0; *pbAutoLogonWithDefault = TRUE; Log(L"GetCredentialCount -> autologon"); }
        return S_OK;
    }
    IFACEMETHODIMP GetCredentialAt(DWORD i, ICredentialProviderCredential** pp)
    {
        *pp = nullptr; if (i != 0 || !_cred) return E_INVALIDARG;
        return _cred->QueryInterface(IID_PPV_ARGS(pp));
    }
    IFACEMETHODIMP SetUserArray(ICredentialProviderUserArray* users)
    {
        if (_cred) { _cred->Release(); _cred = nullptr; }
        PWSTR wantSid = nullptr;
        if (FAILED(ReadSecret(&wantSid, nullptr))) { Log(L"SetUserArray: no secret configured"); return S_OK; }
        DWORD n = 0; users->GetCount(&n);
        for (DWORD i = 0; i < n && !_cred; i++) {
            ICredentialProviderUser* u = nullptr;
            if (FAILED(users->GetAt(i, &u))) continue;
            PWSTR sid = nullptr, qn = nullptr;
            if (SUCCEEDED(u->GetSid(&sid)) && sid && _wcsicmp(sid, wantSid) == 0 &&
                SUCCEEDED(u->GetStringValue(WU_PKEY_QualifiedUserName, &qn)) && qn) {
                _cred = new (std::nothrow) CCredential(this, _cpus, sid, qn);
                Log(L"SetUserArray: tile for %s (%s)", qn, sid);
            }
            CoTaskMemFree(sid); CoTaskMemFree(qn); u->Release();
        }
        if (!_cred) Log(L"SetUserArray: configured user not in list (%lu users)", n);
        CoTaskMemFree(wantSid);
        return S_OK;
    }

    bool IsPending() { return _pendingTick && (GetTickCount64() - _pendingTick) < WU_PENDING_MS; }
    bool ConsumePending() { bool p = IsPending(); _pendingTick = 0; return p; }

private:
    ~CProvider()
    {
        StopThread();
        if (_cred) _cred->Release();
        if (_events) _events->Release();
        if (_stop) CloseHandle(_stop);
        DeleteCriticalSection(&_cs);
        InterlockedDecrement(&g_cRef);
    }
    void StopThread()
    {
        if (_thread) { SetEvent(_stop); WaitForSingleObject(_thread, 5000); CloseHandle(_thread); _thread = nullptr; }
    }
    void Signal()
    {
        _pendingTick = GetTickCount64();
        EnterCriticalSection(&_cs);
        if (_events) _events->CredentialsChanged(_ctx);
        LeaveCriticalSection(&_cs);
    }
    static DWORD WINAPI PipeThread(LPVOID p)
    {
        CProvider* self = (CProvider*)p;
        self->PipeLoop();
        self->Release();
        return 0;
    }
    void PipeLoop()
    {
        SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, FALSE };
        // Only LocalSystem (the WatchUnlock service) may talk to us.
        ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;GA;;;SY)", SDDL_REVISION_1, &sa.lpSecurityDescriptor, nullptr);
        HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        Log(L"pipe listener started");
        while (WaitForSingleObject(_stop, 0) == WAIT_TIMEOUT) {
            HANDLE pipe = CreateNamedPipeW(WU_PIPE_NAME, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                PIPE_UNLIMITED_INSTANCES, 256, 256, 0, &sa);
            if (pipe == INVALID_HANDLE_VALUE) { Log(L"CreateNamedPipe failed %lu", GetLastError()); if (WaitForSingleObject(_stop, 2000) == WAIT_OBJECT_0) break; continue; }
            OVERLAPPED ov = {}; ResetEvent(ev); ov.hEvent = ev;
            BOOL ok = ConnectNamedPipe(pipe, &ov);
            DWORD err = ok ? ERROR_PIPE_CONNECTED : GetLastError();
            if (err == ERROR_IO_PENDING) {
                HANDLE hs[2] = { _stop, ev };
                DWORD w = WaitForMultipleObjects(2, hs, FALSE, INFINITE);
                if (w != WAIT_OBJECT_0 + 1) { CancelIo(pipe); CloseHandle(pipe); break; }
                DWORD dummy; err = GetOverlappedResult(pipe, &ov, &dummy, FALSE) ? ERROR_PIPE_CONNECTED : GetLastError();
            }
            if (err == ERROR_PIPE_CONNECTED) {
                char buf[64] = {}; DWORD rd = 0;
                OVERLAPPED ro = {}; ResetEvent(ev); ro.hEvent = ev;
                if (ReadFile(pipe, buf, sizeof(buf) - 1, &rd, &ro) || GetLastError() == ERROR_IO_PENDING) {
                    if (WaitForSingleObject(ev, 3000) == WAIT_OBJECT_0) GetOverlappedResult(pipe, &ro, &rd, FALSE);
                    else CancelIo(pipe);
                }
                const char* reply = "ERR\n";
                if (rd >= 6 && memcmp(buf, "UNLOCK", 6) == 0) {
                    if (_cred) { reply = "OK\n"; Log(L"UNLOCK received"); Signal(); }
                    else { reply = "NOCRED\n"; Log(L"UNLOCK received but no credential tile"); }
                }
                DWORD wr = 0; OVERLAPPED wo = {}; ResetEvent(ev); wo.hEvent = ev;
                if (WriteFile(pipe, reply, (DWORD)strlen(reply), &wr, &wo) || GetLastError() == ERROR_IO_PENDING)
                    WaitForSingleObject(ev, 2000);
                FlushFileBuffers(pipe);
                DisconnectNamedPipe(pipe);
            }
            CloseHandle(pipe);
        }
        CloseHandle(ev);
        LocalFree(sa.lpSecurityDescriptor);
        Log(L"pipe listener stopped");
    }

    LONG _cRef = 1;
    CRITICAL_SECTION _cs;
    CREDENTIAL_PROVIDER_USAGE_SCENARIO _cpus = CPUS_INVALID;
    ICredentialProviderEvents* _events = nullptr;
    UINT_PTR _ctx = 0;
    CCredential* _cred = nullptr;
    HANDLE _thread = nullptr, _stop = nullptr;
    volatile ULONGLONG _pendingTick = 0;
};

// ---------------------------------------------------------------- credential impl
CCredential::CCredential(CProvider* prov, CREDENTIAL_PROVIDER_USAGE_SCENARIO cpus, PCWSTR sid, PCWSTR qualified)
    : _prov(prov), _cpus(cpus)
{
    InterlockedIncrement(&g_cRef);
    StringCchCopyW(_sid, ARRAYSIZE(_sid), sid);
    StringCchCopyW(_qualified, ARRAYSIZE(_qualified), qualified);
}
CCredential::~CCredential() { if (_events) _events->Release(); InterlockedDecrement(&g_cRef); }

IFACEMETHODIMP CCredential::GetSerialization(CREDENTIAL_PROVIDER_GET_SERIALIZATION_RESPONSE* pcpgsr,
    CREDENTIAL_PROVIDER_CREDENTIAL_SERIALIZATION* pcpcs, PWSTR* ppwszOptionalStatusText,
    CREDENTIAL_PROVIDER_STATUS_ICON* pcpsiOptionalStatusIcon)
{
    *pcpgsr = CPGSR_NO_CREDENTIAL_NOT_FINISHED;
    *ppwszOptionalStatusText = nullptr; *pcpsiOptionalStatusIcon = CPSI_NONE;
    ZeroMemory(pcpcs, sizeof(*pcpcs));
    if (!_prov->ConsumePending()) {           // user clicked the tile without a watch request
        SHStrDupW(s_status, ppwszOptionalStatusText); *pcpsiOptionalStatusIcon = CPSI_WARNING;
        return S_OK;
    }
    PWSTR sid = nullptr, pw = nullptr;
    HRESULT hr = ReadSecret(&sid, &pw);
    if (FAILED(hr)) { Log(L"GetSerialization: ReadSecret failed 0x%08X", hr); return hr; }
    if (_wcsicmp(sid, _sid) != 0) { Log(L"GetSerialization: SID mismatch"); FreeSecretString(sid); FreeSecretString(pw); return E_ACCESSDENIED; }

    // qualified name "DOMAIN\user" (MicrosoftAccount\mail for MSA)
    WCHAR domain[256] = L"", user[256] = L"";
    PCWSTR bs = wcschr(_qualified, L'\\');
    if (bs) { StringCchCopyNW(domain, ARRAYSIZE(domain), _qualified, bs - _qualified); StringCchCopyW(user, ARRAYSIZE(user), bs + 1); }
    else { StringCchCopyW(user, ARRAYSIZE(user), _qualified); DWORD n = ARRAYSIZE(domain); GetComputerNameW(domain, &n); }

    PWSTR prot = nullptr;
    hr = ProtectPassword(pw, _cpus, &prot);
    FreeSecretString(pw); FreeSecretString(sid);
    if (SUCCEEDED(hr)) {
        hr = PackKerb(domain, user, prot, _cpus, &pcpcs->rgbSerialization, &pcpcs->cbSerialization);
        FreeSecretString(prot);
    }
    if (SUCCEEDED(hr)) {
        ULONG pkg = 0; hr = NegotiatePackage(&pkg);
        if (SUCCEEDED(hr)) {
            pcpcs->ulAuthenticationPackage = pkg;
            pcpcs->clsidCredentialProvider = CLSID_WatchUnlockProvider;
            *pcpgsr = CPGSR_RETURN_CREDENTIAL_FINISHED;
            Log(L"GetSerialization: credential returned for %s\\%s (scenario %d)", domain, user, (int)_cpus);
        }
    }
    if (FAILED(hr)) Log(L"GetSerialization failed 0x%08X", hr);
    return hr;
}

IFACEMETHODIMP CCredential::ReportResult(NTSTATUS st, NTSTATUS sub, PWSTR* ppwszOptionalStatusText,
    CREDENTIAL_PROVIDER_STATUS_ICON* pcpsiOptionalStatusIcon)
{
    *ppwszOptionalStatusText = nullptr; *pcpsiOptionalStatusIcon = CPSI_NONE;
    Log(L"ReportResult status=0x%08X sub=0x%08X", (DWORD)st, (DWORD)sub);
    if (st != STATUS_SUCCESS) {
        // كلمة السر المحفوظة لم تُقبل — أعد ضبط WatchUnlock
        SHStrDupW(L"WatchUnlock: \x0644\x0645 \x062A\x064F\x0642\x0628\x0644 \x0643\x0644\x0645\x0629 \x0627\x0644\x0633\x0631 \x0627\x0644\x0645\x062D\x0641\x0648\x0638\x0629", ppwszOptionalStatusText);
        *pcpsiOptionalStatusIcon = CPSI_ERROR;
    }
    return S_OK;
}

// ---------------------------------------------------------------- class factory / exports
class CFactory : public IClassFactory
{
public:
    IFACEMETHODIMP_(ULONG) AddRef() { return 2; }
    IFACEMETHODIMP_(ULONG) Release() { return 1; }
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv)
    {
        static const QITAB qit[] = { QITABENT(CFactory, IClassFactory), { 0 } };
        return QISearch(this, qit, riid, ppv);
    }
    IFACEMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** ppv)
    {
        *ppv = nullptr; if (outer) return CLASS_E_NOAGGREGATION;
        CProvider* p = new (std::nothrow) CProvider();
        if (!p) return E_OUTOFMEMORY;
        HRESULT hr = p->QueryInterface(riid, ppv); p->Release(); return hr;
    }
    IFACEMETHODIMP LockServer(BOOL lock) { lock ? InterlockedIncrement(&g_cRef) : InterlockedDecrement(&g_cRef); return S_OK; }
};
static CFactory g_factory;

STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void** ppv)
{
    *ppv = nullptr;
    if (clsid != CLSID_WatchUnlockProvider) return CLASS_E_CLASSNOTAVAILABLE;
    return g_factory.QueryInterface(riid, ppv);
}
STDAPI DllCanUnloadNow() { return g_cRef > 0 ? S_FALSE : S_OK; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) { g_hinst = h; DisableThreadLibraryCalls(h); }
    return TRUE;
}
