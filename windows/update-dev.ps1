# YaSimsim dev update (run elevated): new service + the YaSimsim window into Program Files\WatchUnlock.
# Keeps the stored Windows password and the current watch token (so the existing watch shortcut keeps working).
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$dest = 'C:\Program Files\WatchUnlock'
Start-Transcript -Path (Join-Path $root 'build\update-dev.log') -Force | Out-Null
try {
    Get-Process YaSimsim -ErrorAction SilentlyContinue | Stop-Process -Force
    Stop-Service WatchUnlock -Force; Start-Sleep 1
    Copy-Item (Join-Path $root 'windows\build\WatchUnlock.exe') "$dest\WatchUnlock.exe" -Force
    Copy-Item (Join-Path $root 'build\YaSimsim.exe') "$dest\YaSimsim.exe" -Force
    if (Test-Path "$dest\ui") { Remove-Item "$dest\ui" -Recurse -Force }
    Copy-Item (Join-Path $root 'app\ui') "$dest\ui" -Recurse -Force
    Copy-Item (Join-Path $root 'shortcut\YaSimsim.shortcut') "$dest\YaSimsim.shortcut" -Force
    if ($env:YASIMSIM_NEWTOKEN -eq '1' -or $args -contains '-NewToken') { & "$dest\WatchUnlock.exe" newtoken; Write-Host "NEW-TOKEN" }
    Start-Service WatchUnlock
    $lnk = Join-Path ([Environment]::GetFolderPath('CommonPrograms')) 'YaSimsim.lnk'
    $s = (New-Object -ComObject WScript.Shell).CreateShortcut($lnk); $s.TargetPath = "$dest\YaSimsim.exe"; $s.WorkingDirectory = $dest; $s.Save()
    Write-Host "UPDATE-OK"
} catch { Write-Host "UPDATE-FAILED: $_"; try { Start-Service WatchUnlock } catch {} }
finally { Stop-Transcript | Out-Null }
Start-Sleep 2
