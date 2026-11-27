@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0app"
if not exist ..\..\build mkdir ..\..\build
rc /nologo /fo ..\..\build\host.res host.rc || exit /b 1
cl /nologo /O2 /W3 /EHsc /std:c++17 /utf-8 /MT /DUNICODE /D_UNICODE /I ..\..\third_party\webview2\build\native\include host.cpp ..\..\build\host.res /Fo..\..\build\ /Fe:..\..\build\YaSimsim.exe /link /SUBSYSTEM:WINDOWS ..\..\third_party\webview2\build\native\x64\WebView2LoaderStatic.lib || exit /b 1
echo BUILD-OK
