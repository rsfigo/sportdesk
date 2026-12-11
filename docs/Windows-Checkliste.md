# Zurück am Windows-PC – Checkliste

Alles wurde unterwegs auf dem Mac gebaut. Diese Punkte gehen nur zuhause.

## 1. Einmalig einrichten

```bat
setx PLATFORMIO_CORE_DIR C:\pio
```

Danach ein neues Terminal öffnen. `platformio.ini` enthält keine Windows-Pfade und keinen COM-Port mehr. Der Port wird automatisch gefunden.

## 2. Begleitprogramm aktualisieren

```bat
cd %USERPROFILE%\Desktop\screen\tools\pclink
pip install -r requirements-win.txt
```

Neu darin sind die `winrt-Windows.UI.Notifications…`-Pakete für Discord. Danach pclink neu starten (`python pclink.py`). Einen Autostart für Windows gibt es noch nicht; das wäre ein kleiner nächster Schritt.

## 3. Firmware flashen

```bat
cd %USERPROFILE%\Desktop\screen
pio run -t upload
```

Die Plattform ist auf Arduino-Core 3.3.13 festgelegt. Der erste Build lädt sie herunter (dauert einige Minuten). pclink gibt den Port beim Flashen von selbst frei.

## 4. Testen (mit WLAN)

- [ ] Fussball: Stern antippen heftet ein; Zeile antippen öffnet die Match-Ansicht.
- [ ] Match-Ansicht: Spielstand, Statistik (Ballbesitz, Schüsse, Ecken …) und Ereignisse. Bei einem Live-Spiel aktualisiert sie sich alle 30 s.
- [ ] Fussball-Benachrichtigungen: ein laufendes Spiel mit Stern markieren und auf Tor, Karte, Halbzeit und Ende warten. Antippen der Meldung öffnet das Spiel.
- [ ] Ohne echtes Spiel: im Seriellen Monitor `fbdemo` eingeben (pclink vorher beenden). Das spielt ein simuliertes Spiel in etwa 25 s durch.
- [ ] Discord: Nachricht von einem zweiten Gerät schicken, während Discord **nicht** im Vordergrund ist. Steht im pclink-Log „Discord aus: …“, nennt die Meldung den Grund, zum Beispiel einen fehlenden Benachrichtigungszugriff unter Einstellungen → Datenschutz und Sicherheit → Benachrichtigungen.
- [ ] Musik und PC-Dashboard unter Windows kurz ansehen (GPU-Temperatur, CPU-Temperatur mit LibreHardwareMonitor).

## 4b. Neu aus Phase 2 (alles auf dem Mac gebaut, unter Windows ungetestet)

- [ ] `pip install -r requirements-win.txt` erneut ausführen (neu: `pycaw` für Mikrofon stumm).
- [ ] Musik: Mehrmals schnell Weiter, Zurück und Play/Pause drücken. Im pclink-Log steht pro Befehl „Neuer Zustand … s nach dem Befehl“ und „Cover für … nach … s“.
- [ ] Shortcuts: Am Display „Am PC bearbeiten“ antippen, dann öffnet sich die Shortcut-App im Browser. Teste je einen Shortcut: Programm starten (aus der Liste), in den Vordergrund holen, Tastenkombination (z. B. ctrl+shift+esc), Lauter/Leiser, Mikrofon, Sperren.
- [ ] Display ohne PC (nur Netzteil): nur Fussball, und MotoGP erst ab etwa 26.2.2027. PC anstecken: PC, Claude und Shortcuts erscheinen.

## 5. Claude (selbst ausführen)

Die Status-Hooks sind auf dem Mac eingetragen. Unter Windows einmal:

```bat
python tools\pclink\claude_setup.py
```

Genehmigungen auf dem Display einschalten. Das betrifft Claudes Sicherheitseinstellungen, deshalb führst du das selbst aus (Mac und Windows je einmal):

```bat
python tools\pclink\claude_setup.py --approvals
```

5-h- und Wochen-Limit auf dem Display (aus der offiziellen Statuszeile von Claude Code; eine eigene Statuszeile bleibt erhalten):

```bat
python tools\pclink\claude_setup.py --statusline
```

Rückgängig machen: `python tools\pclink\claude_setup.py --remove`. Vor jeder Änderung wird `settings.json` nach `settings.json.bak-sportdesk` gesichert.

## Mac (unterwegs)

- pclink läuft per Autostart aus `~/Library/Application Support/SportDesk/pclink`. Nach Änderungen an `tools/pclink` den Autostart neu installieren: `tools/pclink/autostart_mac.sh install`.
- Flashen geht auch, während pclink läuft.
