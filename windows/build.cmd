@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
if not exist build mkdir build
cl /nologo /O2 /W3 /EHsc /std:c++17 /utf-8 /MT /DUNICODE /D_UNICODE /LD src\cp.cpp /Fobuild\ /Fe:build\WatchUnlockCP.dll /link /DEF:src\cp.def secur32.lib advapi32.lib shlwapi.lib ole32.lib gdi32.lib user32.lib credui.lib || exit /b 1
cl /nologo /O2 /W3 /EHsc /std:c++17 /utf-8 /MT /DUNICODE /D_UNICODE src\main.cpp /Fobuild\ /Fe:build\WatchUnlock.exe /link ws2_32.lib bcrypt.lib advapi32.lib || exit /b 1
echo BUILD-OK
