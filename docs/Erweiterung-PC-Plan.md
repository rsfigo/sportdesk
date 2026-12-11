# SportDesk – Erweiterung: PC, Discord, Fussball, Claude

Stand: 9. Dezember 2026

## Ausgangslage (Analyse)

| Bereich | Bestand | Folgerung |
|---|---|---|
| Hardware | ESP32-S3, 4,3" 480×272, resistiver Touch, 8 MB PSRAM, hängt per USB am PC (COM3) | USB ist die PC-Verbindung |
| WLAN | Am Standort nur −82 dBm, Upload vom Gerät zum Router unzuverlässig | PC-Daten **nicht** über WLAN, sondern über das USB-Kabel |
| PC-Kommunikation | bisher keine (USB nur für Flashen + Log) | neu: Begleit-Programm auf dem PC + Protokoll über USB-Seriell |
| Firmware | LVGL 9, Tabs Fussball/MotoGP, Daten-Tasks (ESPN, MotoGP-API), Web-Einstellungen, eigene Schriften | wiederverwenden: Tab-/Widget-Stil, Theme, Schriften, `httpjson` |
| Fussball | ESPN-Scoreboard (HTTP), Antippen eines Spiels = anheften | Antippen löst heute das Anheften aus → genau das Problem beim Scrollen |
| PC (geprüft) | Windows 11, i7-11700F, RTX 3070, Python 3.13 mit pyserial, psutil, pynvml, Pillow, winrt; Spotify + Discord laufen; Claude Code 2.1 | alles Nötige ist vorhanden, keine neuen Pakete |

Geprüfte Schnittstellen (alle offiziell):
- **Musik:** Windows-Medien-API (`GlobalSystemMediaTransportControls`) – sieht Spotify und Chrome/YouTube Music, liefert Titel, Interpret, Album, Cover, Position, Dauer; kann Zurück/Play-Pause/Weiter auslösen.
- **Discord:** Windows-Benachrichtigungen (`UserNotificationListener`) – Zugriff ist erteilt. Discord zeigt Absender, Server/Kanal und Text als Windows-Benachrichtigung. Keine Tokens, keine Client-Mods.
- **PC-Werte:** psutil (CPU, RAM, Netz, Laufwerke, Uptime), NVML (GPU-Last, GPU-Temperatur, VRAM). CPU-Temperatur liefert Windows ohne Zusatzprogramm nicht – wird angezeigt, sobald LibreHardwareMonitor läuft, sonst „n. v.“.
- **Fussball-Details:** ESPN `summary?event=…` – Ballbesitz, Schüsse, aufs Tor, Ecken, Fouls, Karten + Ereignisliste (Tor mit Schütze/Vorlage, Karten, Wechsel, Halbzeit).
- **Claude:** Claude-Code-Hooks (offiziell) für Sessions, Status und Genehmigungen; Verbrauch aus den lokalen Session-Protokollen.

## Architektur

```
 PC: tools/pclink/  (Python, läuft im Hintergrund, ~0 % CPU)
   ├─ media.py     Windows-Medien-API  → Titel/Cover/Position, Steuerbefehle
   ├─ system.py    psutil + NVML       → Werte alle 2 s
   ├─ notify.py    Windows-Benachr.    → Discord-Nachrichten
   ├─ claude.py    Hook-Empfänger (nur 127.0.0.1) → Sessions/Genehmigungen
   └─ link.py      USB-Seriell, findet das Gerät selbst, verbindet automatisch neu
           │  Zeilen "#J{json}" in beide Richtungen, Bilder als RGB565 (base64)
           ▼
 Gerät: src/pclink.*   Protokoll, Herzschlag (PC verbunden ja/nein), Datenablage
        src/notify_ui.*  Benachrichtigungs-Stapel (Discord, Fussball, Claude)
        src/pc_ui.*      Tab „PC“: Musik + System-Dashboard
        src/claude_ui.*  Tab „Claude“: Usage, Sessions, Agents, Genehmigungen
        Fussball: Stern-Button, Match-Ansicht, Ereignis-Benachrichtigungen
```

- **PC erkannt** = Herzschlag vom Begleitprogramm in den letzten 5 s. Ohne PC verschwinden die Tabs PC/Claude und das Mini-Musik-Widget, alles andere läuft wie bisher.
- **Navigation:** untere Leiste Fussball · MotoGP · PC · Claude (PC/Claude nur bei Verbindung). Läuft Musik, zeigt die obere Leiste klein Titel – Interpret (antippen → Musikansicht).
- **Benachrichtigungen:** oben rechts, max. 3 gestapelt, blenden ein, verschwinden nach 6–8 s, antippen = schliessen. Blockieren die Tab-Leisten nicht.
- **Flashen:** das Begleitprogramm gibt COM3 frei, solange eine Firmware hochgeladen wird.

## Reihenfolge

1. **PC-Verbindung + Musik** – Begleitprogramm, Protokoll, Erkennung, Musik-Widget mit Cover, Fortschritt, Touch-Steuerung, Empty State.
2. **PC-Dashboard** – Kacheln: CPU, GPU (Last/Temp/VRAM), RAM, Netz ↑↓ mit Mini-Verlauf, Laufwerke, aktives Fenster, Uptime, Internet, Musik.
3. **Discord** – Benachrichtigungs-Stapel + Discord über Windows-Benachrichtigungen (Absender, Server/Kanal, Text; Profilbild, falls Discord es mitschickt).
4. **Fussball-Stern** – eigener Stern-Button pro Spiel; Antippen des Spiels öffnet nur noch die Details.
5. **Match-Ansicht** – Spielstand, Minute, Statistiken, Ereignisliste; live alle 30 s, solange geöffnet.
6. **Fussball-Benachrichtigungen** – Tor/Rot/Gelb/Halbzeit/Ende für Stern-Spiele, jedes Ereignis genau einmal.
7. **Claude-Dashboard** – Sessions (Running/Idle/Wartet/Fertig/Fehler), Agents, Verbrauch.
8. **Genehmigungen** – Anfrage auf dem Display mit Erlauben/Ablehnen, an genau diese Anfrage gebunden; ohne Antwort erscheint der normale Dialog am PC. Die Hook-Konfiguration aktivierst du selbst (betrifft Claudes Sicherheitseinstellungen).

## Grenzen (ehrlich)

- CPU-Temperatur: nur mit LibreHardwareMonitor (Zusatzprogramm, muss als Admin laufen).
- Discord: nur Nachrichten, für die Discord eine Windows-Benachrichtigung zeigt (nicht, wenn Discord im Vordergrund ist oder der Kanal stummgeschaltet ist).
- Claude-Limits (z. B. 5-h-Fenster): nur soweit Claude Code sie über offizielle Wege (Statuszeile/Hooks) herausgibt – sonst nicht angezeigt, nichts geschätzt.
- Flash: mit dem Partitionsschema jetzt 47 % belegt (1,9 von 4 MB); Bilder kommen trotzdem vom PC, keine zusätzlichen Schriften.

## Stand (11.12.2026, auf dem Mac gebaut)

| Schritt | Stand |
|---|---|
| 1 PC-Verbindung + Musik | fertig, Windows und Mac (Mac: Spotify/Musik per AppleScript) |
| 2 PC-Dashboard | fertig, Windows und Mac (Mac: keine Temperaturen) |
| 3 Discord | Stapel fertig; Discord-Teil `tools/pclink/notify_win.py` geschrieben, **auf Windows ungetestet** |
| 4 Fussball-Stern | fertig, mit WLAN ungetestet |
| 5 Match-Ansicht | fertig (ESPN `summary`: Statistik + Ereignisse), mit WLAN ungetestet |
| 6 Fussball-Benachrichtigungen | fertig; Ablauf mit simuliertem Spiel geprüft (Befehl `fbdemo`), mit echten Spielen ungetestet |
| 7 Claude-Dashboard | fertig, inkl. Gesamt-Tokens in der Kopfzeile |
| 8 Genehmigungen | fertig; Hook aktivierst du selbst (siehe Checkliste) |

Zusätzlich: Die WLAN-Einrichtung erscheint nur noch von selbst, wenn gar kein WLAN gespeichert ist; sonst über Antippen des WLAN-Symbols.

Zuhause erledigen: [Windows-Checkliste](Windows-Checkliste.md).

## Phase 2 (11.12.2026)

| Punkt | Stand | Geprüft |
|---|---|---|
| Tabs je nach Verbindung | Fussball immer; PC, Claude, Shortcuts nur, solange pclink Herzschläge schickt (reine USB-Stromversorgung zählt nicht). Der gewählte Tab bleibt gespeichert und kommt mit dem PC zurück. Der Name des PCs steht in der Kopfzeile. | Mac: Trennen und Wiederverbinden per Pause von pclink |
| MotoGP-Tab | Sichtbar von 7 Tagen vor bis 2 Tage nach einem GP-Wochenende und während Live-Timing; sonst ausgeblendet. Quelle: offizieller Kalender (api.motogp.pulselive.com). | Kalender 2027 abgerufen (22 GPs, Start 5.3.2027); Ein- und Ausblenden mit WLAN ungetestet |
| Uhrzeit vom PC | Ohne WLAN übernimmt das Display die Uhrzeit vom PC. | Mac |
| Shortcuts | Tab mit Kategorien; antippen führt aus, gedrückt halten verschiebt oder löscht. Shortcut-App unter http://127.0.0.1:47812 (Name, Symbol, Farbe, Kategorie, Reihenfolge, Testen, Duplizieren). Feste Aktionstypen, keine Shell. | Mac: Anlegen, Speichern, Fehlermeldungen, Zugriffsschutz. Tastenkombinationen am Mac brauchen Bedienungshilfen-Zugriff; Windows-Aktionen ungetestet |
| Claude Live-Zähler | Zählt bei jedem echten neuen Wert sichtbar hoch. Protokolle werden jede Sekunde geprüft (rund 6 ms). Dazu Input, Output, Cache schreiben, Cache lesen, Tokens pro Session und pro Agent. | Daten am Mac; Animation nicht am Display angesehen |
| 5-h- und Wochen-Limit | Aus der offiziellen Claude-Code-Statuszeile (`rate_limits`, nur bei Pro/Max). Ohne diese Quelle zeigt das Display einen Hinweis statt Prozentwerten. | Weiterleitung getestet; muss mit `claude_setup.py --statusline` eingeschaltet werden |
| Spotify | Titel sofort, Cover parallel; Cover-Cache; stückweise Übertragung mit Nachfordern; Hänger von Spotify überbrückt; nach einem Tastendruck Abfrage im 100-ms-Takt; Windows zusätzlich per Ereignis. | Mac: Titelwechsel in 0,15–0,65 s, Cover nach 0,6–1,2 s, kein Cover nachgefordert. Windows ungetestet |
