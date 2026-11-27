// WatchUnlock - shared definitions (credential provider + service)
#pragma once
#include <windows.h>

// {7916B95B-107E-49F3-9976-EF2E504DBD43}
static const GUID CLSID_WatchUnlockProvider =
{ 0x7916b95b, 0x107e, 0x49f3, { 0x99, 0x76, 0xef, 0x2e, 0x50, 0x4d, 0xbd, 0x43 } };
#define WU_CLSID_STR   L"{7916B95B-107E-49F3-9976-EF2E504DBD43}"

#define WU_PIPE_NAME   L"\\\\.\\pipe\\WatchUnlockCP"
#define WU_SECRET_CRED L"L$WatchUnlockCred"     // LSA private data: "<SID>\n<password>"
#define WU_REG_KEY     L"SOFTWARE\\WatchUnlock" // HKLM: TokenHash (hex sha256), Port (DWORD)
#define WU_DATA_DIR    L"C:\\ProgramData\\WatchUnlock"
#define WU_DEFAULT_PORT 47811
#define WU_PENDING_MS  20000                    // an unlock request is valid for 20 s
