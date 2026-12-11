# SportDesk Studio (Windows) - startet den Editor in einem eigenen Fenster.
# Prueft, ob SportDesk Link laeuft, und oeffnet http://127.0.0.1:47812/editor/ mit Edge (oder Chrome) im App-Modus.
$ErrorActionPreference = "SilentlyContinue"
$url = "http://127.0.0.1:47812/editor/"
function Test-Link { try { (Invoke-WebRequest -Uri $url -UseBasicParsing -TimeoutSec 2).StatusCode -eq 200 } catch { $false } }

if (-not (Test-Link)) {
  # SportDesk Link starten: ueber den Autostart-Eintrag (autostart_win.ps1), sonst das Startskript im Projekt
  $lnk = Join-Path ([Environment]::GetFolderPath("Startup")) "SportDesk Link.lnk"
  $start = Join-Path $PSScriptRoot "..\..\pclink\start_win.cmd"
  if (Test-Path $lnk) { Start-Process -FilePath $lnk }
  elseif (Test-Path $start) { Start-Process -FilePath $start -WindowStyle Hidden }
  for ($i = 0; $i -lt 20 -and -not (Test-Link); $i++) { Start-Sleep -Milliseconds 500 }
}
if (-not (Test-Link)) {
  Add-Type -AssemblyName PresentationFramework
  [System.Windows.MessageBox]::Show("SportDesk Link läuft nicht.`n`nBitte zuerst SportDesk Link starten (tools\pclink).", "SportDesk Studio", "OK", "Warning") | Out-Null
  exit 1
}
$profile = Join-Path $env:LOCALAPPDATA "SportDesk\studio-window"
$browsers = @(
  "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe",
  "$env:ProgramFiles\Microsoft\Edge\Application\msedge.exe",
  "$env:ProgramFiles\Google\Chrome\Application\chrome.exe",
  "${env:ProgramFiles(x86)}\Google\Chrome\Application\chrome.exe",
  "$env:LOCALAPPDATA\Google\Chrome\Application\chrome.exe"
)
foreach ($b in $browsers) {
  if (Test-Path $b) {
    Start-Process -FilePath $b -ArgumentList "--app=$url", "--user-data-dir=`"$profile`"", "--window-size=1440,900", "--no-first-run", "--no-default-browser-check"
    exit 0
  }
}
Start-Process $url
