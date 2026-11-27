# YaSimsim for Windows - installer (run Install.cmd, it asks for administrator rights once).
$ErrorActionPreference = 'Stop'
$src   = Split-Path -Parent $MyInvocation.MyCommand.Path
$dest  = 'C:\Program Files\WatchUnlock'
$data  = 'C:\ProgramData\WatchUnlock'
$clsid = '{7916B95B-107E-49F3-9976-EF2E504DBD43}'
$exe   = Join-Path $dest 'WatchUnlock.exe'
$dll   = Join-Path $dest 'WatchUnlockCP.dll'
Start-Transcript -Path (Join-Path $env:TEMP 'YaSimsim-install.log') -Force | Out-Null
try {
    Write-Host "`n== YaSimsim : installation ==`n"
    Get-Process YaSimsim -ErrorAction SilentlyContinue | Stop-Process -Force
    if (Get-Service WatchUnlock -ErrorAction SilentlyContinue) { Stop-Service WatchUnlock -Force -ErrorAction SilentlyContinue; Start-Sleep 1 }
    New-Item -ItemType Directory -Force -Path $dest, $data | Out-Null
    foreach ($f in 'WatchUnlock.exe', 'YaSimsim.exe', 'YaSimsim.shortcut') { Copy-Item (Join-Path $src $f) (Join-Path $dest $f) -Force }
    try { Copy-Item (Join-Path $src 'WatchUnlockCP.dll') $dll -Force }
    catch { Rename-Item $dll ("WatchUnlockCP.old." + (Get-Date -Format yyyyMMddHHmmss) + ".dll") -Force; Copy-Item (Join-Path $src 'WatchUnlockCP.dll') $dll -Force }
    if (Test-Path "$dest\ui") { Remove-Item "$dest\ui" -Recurse -Force }
    Copy-Item (Join-Path $src 'ui') "$dest\ui" -Recurse -Force
    & icacls $data /inheritance:r /grant:r '*S-1-5-18:(OI)(CI)F' '*S-1-5-32-544:(OI)(CI)F' /T /Q | Out-Null
    Write-Host "[1/6] files copied"

    $hasToken = $false
    try { $hasToken = [bool](Get-ItemProperty 'HKLM:\SOFTWARE\WatchUnlock' -Name TokenHash -ErrorAction Stop).TokenHash } catch {}
    if (-not $hasToken) { & $exe newtoken | Out-Null; Write-Host "[2/6] Apple Watch secret created" } else { Write-Host "[2/6] Apple Watch secret kept" }

    if (-not (Get-Service WatchUnlock -ErrorAction SilentlyContinue)) {
        New-Service -Name WatchUnlock -BinaryPathName "`"$exe`" service" -StartupType Automatic `
            -DisplayName 'YaSimsim' -Description 'YaSimsim: unlock this PC from your Mac (Touch ID) or Apple Watch (local network / Tailscale only).' | Out-Null
        & sc.exe failure WatchUnlock reset= 86400 actions= restart/5000/restart/5000/restart/30000 | Out-Null
    }
    Start-Service WatchUnlock
    Write-Host "[3/6] service running"

    Get-NetFirewallRule -DisplayName 'WatchUnlock' -ErrorAction SilentlyContinue | Remove-NetFirewallRule
    Get-NetFirewallRule -DisplayName 'YaSimsim' -ErrorAction SilentlyContinue | Remove-NetFirewallRule
    New-NetFirewallRule -DisplayName 'YaSimsim' -Direction Inbound -Action Allow -Program $exe -Protocol TCP `
        -LocalPort 47811 -RemoteAddress LocalSubnet, '100.64.0.0/10' -Profile Any | Out-Null
    Write-Host "[4/6] firewall: local network + Tailscale only"

    Write-Host "[5/6] Windows password of this account:"
    & $exe setup $env:USERNAME
    if ($LASTEXITCODE -ne 0) { throw "password setup did not complete (code $LASTEXITCODE)" }

    New-Item -Force -Path "Registry::HKEY_CLASSES_ROOT\CLSID\$clsid" -Value 'YaSimsim' | Out-Null
    New-Item -Force -Path "Registry::HKEY_CLASSES_ROOT\CLSID\$clsid\InprocServer32" -Value $dll | Out-Null
    New-ItemProperty -Force -Path "Registry::HKEY_CLASSES_ROOT\CLSID\$clsid\InprocServer32" -Name ThreadingModel -Value 'Apartment' | Out-Null
    New-Item -Force -Path "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Authentication\Credential Providers\$clsid" -Value 'YaSimsim' | Out-Null
    $lnk = Join-Path ([Environment]::GetFolderPath('CommonPrograms')) 'YaSimsim.lnk'
    $s = (New-Object -ComObject WScript.Shell).CreateShortcut($lnk); $s.TargetPath = "$dest\YaSimsim.exe"; $s.WorkingDirectory = $dest; $s.Save()
    Write-Host "[6/6] sign-in option + Start menu shortcut"
    Write-Host "`nINSTALL-OK"
    Start-Process "$dest\YaSimsim.exe"
}
catch { Write-Host "`nINSTALL-FAILED: $_" -ForegroundColor Red }
finally { Stop-Transcript | Out-Null }
Read-Host "`nPress Enter to close"
