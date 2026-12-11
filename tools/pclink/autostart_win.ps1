# SportDesk Link beim Anmelden an Windows automatisch starten (nur fuer deinen Benutzer, ohne Adminrechte).
#   powershell -ExecutionPolicy Bypass -File autostart_win.ps1 install   einrichten und sofort starten
#   powershell -ExecutionPolicy Bypass -File autostart_win.ps1 remove    wieder entfernen
#   powershell -ExecutionPolicy Bypass -File autostart_win.ps1 status    laeuft er?
# pclink wird nach %LOCALAPPDATA%\SportDesk\pclink kopiert (wie am Mac): der Projektordner darf sich aendern oder
# in OneDrive liegen, ohne dass der laufende pclink stoert. Nach Aenderungen an tools\pclink erneut "install".
# Log: %LOCALAPPDATA%\SportDesk\pclink\pclink.log
param([Parameter(Position = 0)][string]$Action = "status")
$ErrorActionPreference = "Stop"

$Src = $PSScriptRoot
$Here = Join-Path $env:LOCALAPPDATA "SportDesk\pclink"
$Lnk = Join-Path ([Environment]::GetFolderPath("Startup")) "SportDesk Link.lnk"

function Get-Pythonw {
  # pythonw.exe = Python ohne Konsolenfenster. Gesucht ueber python.exe, dann direkt, dann den py-Starter.
  foreach ($c in @("python", "py")) {
    $cmd = Get-Command $c -ErrorAction SilentlyContinue
    if (-not $cmd) { continue }
    $pyArgs = if ($c -eq "py") { @("-3", "-c") } else { @("-c") }
    # try: der Store-Platzhalter "python.exe" (ohne installiertes Python) meldet sich nur mit einem Fehler
    $exe = try { & $cmd.Source @pyArgs "import sys; print(sys.executable)" 2>$null } catch { $null }
    if ($exe -and (Test-Path $exe)) {
      $w = Join-Path (Split-Path $exe) "pythonw.exe"
      if (Test-Path $w) { return $w }
    }
  }
  $cmd = Get-Command pythonw -ErrorAction SilentlyContinue
  if ($cmd) { return $cmd.Source }
  return $null
}

function Get-Running {
  Get-CimInstance Win32_Process -Filter "Name='pythonw.exe' OR Name='python.exe'" -ErrorAction SilentlyContinue |
    Where-Object { $_.CommandLine -and $_.CommandLine -like "*pclink.py*" }
}

function Stop-Pclink {
  $p = @(Get-Running)
  foreach ($x in $p) { Stop-Process -Id $x.ProcessId -Force -ErrorAction SilentlyContinue }
  if ($p.Count) { Start-Sleep -Seconds 2 }   # USB-Port und Server-Ports freigeben lassen
}

switch ($Action) {
  "install" {
    $pyw = Get-Pythonw
    if (-not $pyw) { Write-Host "Python nicht gefunden. Installieren: winget install Python.Python.3.12"; exit 1 }
    Stop-Pclink
    New-Item -ItemType Directory -Force -Path $Here, (Join-Path $Here "editor\fonts") | Out-Null
    Copy-Item (Join-Path $Src "*.py"), (Join-Path $Src "*.html"), (Join-Path $Src "start_win.cmd"),
              (Join-Path $Src "requirements-win.txt") -Destination $Here -Force
    Copy-Item (Join-Path $Src "..\fonts\FontAwesome5.woff") -Destination $Here -Force   # Symbole der Shortcut-App
    # Editor (SportDesk Studio): Seite, Vorschau-Engine (WebAssembly), Schriften
    $ed = Join-Path $Src "..\editor"
    Remove-Item (Join-Path $Here "editor\*") -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path (Join-Path $Here "editor\fonts") | Out-Null
    foreach ($pat in @("*.html", "*.js", "*.css", "*.wasm", "*.woff", "*.png")) {
      Copy-Item (Join-Path $ed $pat) -Destination (Join-Path $Here "editor") -Force
    }
    foreach ($pat in @("*.ttf", "*.json", "OFL.txt")) {
      Copy-Item (Join-Path $ed "fonts\$pat") -Destination (Join-Path $Here "editor\fonts") -Force
    }
    $sh = New-Object -ComObject WScript.Shell
    $s = $sh.CreateShortcut($Lnk)
    $s.TargetPath = $pyw
    $s.Arguments = "`"$Here\pclink.py`""
    $s.WorkingDirectory = $Here
    $s.Description = "SportDesk Link (Verbindung zum SportDesk-Display)"
    $s.Save()
    Start-Process -FilePath $pyw -ArgumentList "`"$Here\pclink.py`"" -WorkingDirectory $Here
    Start-Sleep -Seconds 3
    if (@(Get-Running).Count) { Write-Host "Eingerichtet und gestartet: $Lnk" }
    else { Write-Host "Eingerichtet, aber pclink laeuft nicht. Fehler stehen in $Here\pclink.log"; exit 1 }
  }
  "remove" {
    Stop-Pclink
    Remove-Item $Lnk -ErrorAction SilentlyContinue
    Write-Host "Entfernt (Dateien in $Here bleiben; Einstellungen liegen in %USERPROFILE%\.sportdesk)."
  }
  "status" {
    $p = @(Get-Running)
    Write-Host ("Autostart: " + $(if (Test-Path $Lnk) { "eingerichtet" } else { "nicht eingerichtet" }))
    Write-Host ("pclink:    " + $(if ($p.Count) { "laeuft (PID " + ($p.ProcessId -join ", ") + ")" } else { "laeuft nicht" }))
  }
  default { Write-Host "Aufruf: autostart_win.ps1 install | remove | status"; exit 1 }
}
