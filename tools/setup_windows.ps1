# SportDesk unter Windows einrichten - alles in einem Durchgang, ohne Adminrechte.
# Start: Doppelklick auf "Windows-Einrichtung.cmd" im Projektordner (oder: powershell -ExecutionPolicy Bypass -File tools\setup_windows.ps1)
# Darf beliebig oft laufen (z. B. nach "git pull"), es ersetzt nur die eigenen Eintraege.
#
#  1. Python pruefen (3.10 oder neuer)
#  2. Pakete fuer pclink installieren (requirements-win.txt)
#  3. PlatformIO: kurzer Ordner C:\pio (260-Zeichen-Grenze von Windows)
#  4. pclink kopieren, Autostart einrichten und starten
#  5. SportDesk Studio ins Startmenue und auf den Desktop
#  6. Claude Code: Status-Hooks und Statuszeile (Genehmigungen am Display NICHT - die schaltest du selbst ein)
$ErrorActionPreference = "Stop"
$Root = Split-Path $PSScriptRoot
$Pc = Join-Path $Root "tools\pclink"
$Here = Join-Path $env:LOCALAPPDATA "SportDesk\pclink"
$failed = @()

function Step($n, $text) { Write-Host ""; Write-Host "[$n/6] $text" -ForegroundColor Cyan }
function Ok($text) { Write-Host "      OK  $text" -ForegroundColor Green }
function Warn($text) { Write-Host "      !!  $text" -ForegroundColor Yellow }

# ---------------------------------------------------------------- 1. Python
Step 1 "Python"
$py = $null
foreach ($c in @("python", "py")) {
  $cmd = Get-Command $c -ErrorAction SilentlyContinue
  if (-not $cmd) { continue }
  $a = if ($c -eq "py") { @("-3", "-c") } else { @("-c") }
  # try: der Store-Platzhalter "python.exe" (ohne installiertes Python) meldet sich nur mit einem Fehler
  $exe = try { & $cmd.Source @a "import sys; print(sys.executable if sys.version_info >= (3, 10) else '')" 2>$null } catch { $null }
  if ($exe -and (Test-Path $exe)) { $py = $exe; break }
}
if (-not $py) {
  Warn "Python 3.10+ nicht gefunden."
  $ans = Read-Host "      Jetzt mit winget installieren (Python 3.12)? [j/n]"
  if ($ans -match "^[jJyY]") {
    winget install --id Python.Python.3.12 -e --scope user --accept-package-agreements
    Write-Host "      Python ist installiert. Bitte dieses Fenster schliessen und die Einrichtung noch einmal starten."
  }
  Read-Host "Enter zum Beenden"
  exit 1
}
Ok $py

# ---------------------------------------------------------------- 2. Pakete
Step 2 "Pakete fuer pclink"
& $py -m pip install --user --upgrade --disable-pip-version-check -q -r (Join-Path $Pc "requirements-win.txt")
if ($LASTEXITCODE -eq 0) { Ok "requirements-win.txt" } else { Warn "pip meldet einen Fehler (siehe oben)"; $failed += "Pakete" }

# ---------------------------------------------------------------- 3. PlatformIO
Step 3 "PlatformIO-Ordner"
if ([Environment]::GetEnvironmentVariable("PLATFORMIO_CORE_DIR", "User")) {
  Ok ("schon gesetzt: " + [Environment]::GetEnvironmentVariable("PLATFORMIO_CORE_DIR", "User"))
} else {
  [Environment]::SetEnvironmentVariable("PLATFORMIO_CORE_DIR", "C:\pio", "User")
  Ok "PLATFORMIO_CORE_DIR = C:\pio (gilt fuer neu geoeffnete Terminals und VS Code)"
}

# ---------------------------------------------------------------- 4. pclink + Autostart
Step 4 "pclink: Autostart"
& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $Pc "autostart_win.ps1") install
if ($LASTEXITCODE -eq 0) { Ok "laeuft jetzt und startet bei jeder Anmeldung" } else { $failed += "pclink" }

# ---------------------------------------------------------------- 5. Studio
Step 5 "SportDesk Studio"
& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $Root "tools\editor\launch\install_windows.ps1")
if ($LASTEXITCODE -eq 0) { Ok "Startmenue und Desktop" } else { $failed += "Studio" }

# ---------------------------------------------------------------- 6. Claude Code
Step 6 "Claude Code"
if (Test-Path (Join-Path $env:USERPROFILE ".claude")) {
  # aus der kopierten Fassung: die Hooks zeigen dann nicht in den Projektordner (darf sich aendern)
  $cs = Join-Path $Here "claude_setup.py"
  if (-not (Test-Path $cs)) { $cs = Join-Path $Pc "claude_setup.py" }
  & $py $cs
  & $py $cs --statusline
  if ($LASTEXITCODE -eq 0) { Ok "Status-Hooks und Statuszeile eingetragen" } else { $failed += "Claude" }
  Write-Host "      Genehmigungen am Display schaltest du bei Bedarf selbst ein:"
  Write-Host "      python `"$cs`" --approvals"
} else {
  Warn "Claude Code ist hier nicht eingerichtet (kein Ordner %USERPROFILE%\.claude) - uebersprungen"
}

Write-Host ""
if ($failed.Count) { Write-Host ("Fertig, mit Problemen bei: " + ($failed -join ", ")) -ForegroundColor Yellow }
else { Write-Host "Fertig. Display per USB anstecken - nach ein paar Sekunden erscheinen PC, Claude und Shortcuts." -ForegroundColor Green }
Write-Host "Log von pclink: $Here\pclink.log"
Read-Host "Enter zum Beenden"
