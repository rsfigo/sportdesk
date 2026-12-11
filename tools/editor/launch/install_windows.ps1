# Legt Verknuepfungen "SportDesk Studio" im Startmenue und auf dem Desktop an.
#   Rechtsklick > "Mit PowerShell ausfuehren"   (oder: powershell -ExecutionPolicy Bypass -File install_windows.ps1)
#   Entfernen: powershell -ExecutionPolicy Bypass -File install_windows.ps1 -Remove
param([switch]$Remove)
$name = "SportDesk Studio.lnk"
$targets = @(
  (Join-Path ([Environment]::GetFolderPath("Programs")) $name),
  (Join-Path ([Environment]::GetFolderPath("Desktop")) $name)
)
if ($Remove) { $targets | ForEach-Object { Remove-Item $_ -ErrorAction SilentlyContinue }; Write-Host "Entfernt."; exit 0 }
$shell = New-Object -ComObject WScript.Shell
foreach ($t in $targets) {
  $s = $shell.CreateShortcut($t)
  $s.TargetPath = "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe"
  $s.Arguments = "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File `"$PSScriptRoot\studio.ps1`""
  $s.WorkingDirectory = $PSScriptRoot
  $s.IconLocation = "$PSScriptRoot\studio.ico"
  $s.Description = "Visueller Editor für das SportDesk-Display"
  $s.WindowStyle = 7
  $s.Save()
}
Write-Host "Fertig: SportDesk Studio im Startmenü und auf dem Desktop."
