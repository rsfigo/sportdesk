# Zurück am Windows-PC – Checkliste

Alles wurde unterwegs auf dem Mac gebaut. Die Einrichtung unter Windows erledigt ein einziges Skript. Danach läuft alles von selbst, wie am Mac.

## 1. Neuesten Stand holen

**Ist `Desktop\screen` schon eine Git-Kopie** (es gibt einen Ordner `.git` darin)?

```bat
cd %USERPROFILE%\Desktop\screen
git pull
```

**Sonst** den alten Ordner umbenennen (z. B. in `screen-alt`) und neu holen:

```bat
cd %USERPROFILE%\Desktop
git clone https://github.com/rsfigo/sportdesk.git screen
```

Kein Git installiert? `winget install Git.Git`, danach ein neues Terminal öffnen.

Deine Einstellungen gehen dabei nicht verloren. Shortcuts, Editor-Seiten und Claude-Zähler liegen in `%USERPROFILE%\.sportdesk`, nicht im Projektordner.

## 2. Einrichten – Doppelklick

**`Windows-Einrichtung.cmd`** im Projektordner doppelklicken. Das Skript erledigt alles in einem Durchgang, ohne Adminrechte, und darf beliebig oft laufen, z. B. nach jedem `git pull`:

1. Prüft Python (3.10 oder neuer). Fehlt es, bietet es die Installation per winget an. Danach das Skript noch einmal starten.
2. Installiert die Pakete für pclink.
3. Setzt `PLATFORMIO_CORE_DIR=C:\pio`. Das ist nötig wegen der 260-Zeichen-Grenze für Pfade.
4. Kopiert pclink nach `%LOCALAPPDATA%\SportDesk\pclink`, richtet den **Autostart** ein und startet ihn sofort. Ein älterer, von Hand gestarteter pclink wird dabei beendet.
5. Legt **SportDesk Studio** im Startmenü und auf dem Desktop an.
6. Trägt bei Claude Code die Status-Hooks und die Statuszeile ein.

Am Ende steht „Fertig“ oder eine Liste der Schritte mit Problemen.

**Genehmigungen am Display** (Erlauben/Ablehnen) schaltest du bewusst selbst ein, weil sie Claudes Sicherheitseinstellungen betreffen. Den Befehl dafür zeigt das Skript am Ende an.

## 3. Firmware flashen

Den Mac-Stand hat das Display schon. Nur nötig, wenn du am Windows-PC etwas an der Firmware änderst. Vorher **ein neues Terminal öffnen**, wegen Schritt 3.

```bat
cd %USERPROFILE%\Desktop\screen
pio run -t upload
```

Der erste Build lädt die Plattform herunter und dauert einige Minuten. pclink gibt den Port beim Flashen von selbst frei.

## 4. Kurz testen (5 Minuten)

Display per USB anstecken.

- [ ] **Verbindung:** nach ein paar Sekunden erscheinen die Tabs PC, Claude und Shortcuts.
- [ ] **Autostart:** PC neu starten oder ab- und wieder anmelden. Das Display verbindet sich ohne dein Zutun.
- [ ] **PC-Tab:** CPU, RAM, GPU und Netzwerk bewegen sich.
- [ ] **Musik:** Spotify starten; Titel und Cover erscheinen, Weiter/Pause am Display funktionieren.
- [ ] **Claude-Limits:** etwas in Claude schreiben (App oder Terminal). Spätestens nach etwa 10 Minuten zeigt das Display 5 h und Woche mit Prozent und Balken, ohne dass ein Terminal offen sein muss.
- [ ] **„Claude öffnen“:** ein anderes Programm in den Vordergrund holen, warten, bis eine längere Claude-Antwort fertig ist, dann am Display „Claude öffnen“ tippen. Das Claude-Fenster kommt nach vorn.
- [ ] **Editor:** SportDesk Studio vom Desktop starten. Eine Seite ändern, in „Profile“ für „Windows“ auswählen, dann aktualisiert sich das Display nach ein paar Sekunden.
- [ ] **Abgleich mit dem Mac:** Seiten, die du am Mac gebaut hast, tauchen in der Bibliothek auf, sobald das Display angesteckt ist.
- [ ] **Shortcuts:** am Display „Am PC bearbeiten“, dann je einen Shortcut probieren (Programm starten, Tastenkürzel, Lauter/Leiser).
- [ ] **Discord** (optional): Nachricht von einem zweiten Gerät schicken, während Discord nicht im Vordergrund ist.

## Wenn etwas nicht geht

- **Log:** `%LOCALAPPDATA%\SportDesk\pclink\pclink.log`. Die letzten Zeilen nennen meist den Grund.
- **Läuft pclink?** `powershell -ExecutionPolicy Bypass -File tools\pclink\autostart_win.ps1 status`
- **Pakete schlagen fehl:** Bei sehr neuem Python (3.14) fehlen manchen Windows-Paketen eventuell noch fertige Builds. Dann Python 3.12 installieren (`winget install Python.Python.3.12`) und die Einrichtung erneut starten.
- **Limits kommen nicht:** Im Log steht „Limits: …“ mit dem Grund. Bei „claude-Kommandozeile nicht gefunden“ fehlt Claude Code als Kommandozeile; ohne sie kommen die Limits nur über die Statuszeile, wenn Claude im Terminal läuft. Abschalten lässt sich die eigene Abfrage mit einer leeren Datei `%USERPROFILE%\.sportdesk\limits_off`.
- **Kurz aufblitzende Konsolenfenster** bei jeder Claude-Aktion: Dann bitte melden, das liesse sich umstellen.
- **Autostart entfernen:** `powershell -ExecutionPolicy Bypass -File tools\pclink\autostart_win.ps1 remove`

## Mac (unterwegs)

- pclink läuft per Autostart aus `~/Library/Application Support/SportDesk/pclink`. Nach Änderungen an `tools/pclink`: `tools/pclink/autostart_mac.sh install`.
- Flashen geht auch, während pclink läuft.
