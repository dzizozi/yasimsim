# YaSimsim for Windows - uninstaller (run Uninstall.cmd). Removes the sign-in option first (safest step).
$clsid = '{7916B95B-107E-49F3-9976-EF2E504DBD43}'
Get-Process YaSimsim -ErrorAction SilentlyContinue | Stop-Process -Force
Remove-Item -Recurse -Force "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Authentication\Credential Providers\$clsid" -ErrorAction SilentlyContinue
Remove-Item -Recurse -Force "Registry::HKEY_CLASSES_ROOT\CLSID\$clsid" -ErrorAction SilentlyContinue
Stop-Service WatchUnlock -Force -ErrorAction SilentlyContinue
& 'C:\Program Files\WatchUnlock\WatchUnlock.exe' clear | Out-Null
& sc.exe delete WatchUnlock | Out-Null
Get-NetFirewallRule -DisplayName 'YaSimsim', 'WatchUnlock' -ErrorAction SilentlyContinue | Remove-NetFirewallRule
Remove-Item -Recurse -Force 'HKLM:\SOFTWARE\WatchUnlock' -ErrorAction SilentlyContinue
Remove-Item -Force (Join-Path ([Environment]::GetFolderPath('CommonPrograms')) 'YaSimsim.lnk') -ErrorAction SilentlyContinue
Remove-Item -Recurse -Force 'C:\Program Files\WatchUnlock' -ErrorAction SilentlyContinue   # the DLL may stay until reboot
Write-Host "UNINSTALL-OK"
Read-Host "Press Enter to close"
