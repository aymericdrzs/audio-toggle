# Installe bin\AudioToggle.exe (ou celui posÃ© Ã  cÃ´tÃ© de ce script) dans %LOCALAPPDATA%\Programs\AudioToggle,
# crÃ©e un raccourci Â« Audio Toggle Â» dans le menu DÃ©marrer et lance l'application. Aucun droit administrateur.
$ErrorActionPreference = 'Stop'
$exe = Join-Path $PSScriptRoot 'bin\AudioToggle.exe'
if (-not (Test-Path $exe)) { $exe = Join-Path $PSScriptRoot 'AudioToggle.exe' }
if (-not (Test-Path $exe)) { throw 'AudioToggle.exe introuvable : tÃ©lÃ©chargez-le depuis les Releases ou lancez build.ps1' }
$dst = Join-Path $env:LOCALAPPDATA 'Programs\AudioToggle'
Get-Process AudioToggle -ErrorAction SilentlyContinue | ForEach-Object { $_.Kill(); $_.WaitForExit(5000) | Out-Null }
New-Item -ItemType Directory -Force $dst | Out-Null
Copy-Item $exe $dst -Force
$s = (New-Object -ComObject WScript.Shell).CreateShortcut("$env:APPDATA\Microsoft\Windows\Start Menu\Programs\Audio Toggle.lnk")
$s.TargetPath = Join-Path $dst 'AudioToggle.exe'
$s.WorkingDirectory = $dst
$s.Description = 'Basculer la sortie audio'
$s.Save()
Start-Process (Join-Path $dst 'AudioToggle.exe')
Write-Host "OK : Audio Toggle installÃ© dans $dst"