# SportDesk Studio – Testbericht (11.12.2026, MacBook + Guition JC4827W543)

Legende: ✅ am echten Gerät/Server geprüft · 🧪 automatisch geprüft (Skript/Simulation) · ⬜ noch offen

## Ende zu Ende

| # | Test | Ergebnis |
|---|---|---|
| 1 | Firmware mit Layout-Engine, Speicher und Start-Tab bootet | ✅ „Speicher: 1128 von 1152 KB frei“ |
| 2 | Editor startet: Vorschau-Engine, Schriften und echte Daten vom Display | ✅ Vorlage „Claude“ mit echten Token-Zahlen |
| 3 | Widget wählen, Inspektor zeigt Daten, Darstellung, Position, Schrift | ✅ |
| 4 | Ziehen mit Fanglinien und Raster | ✅ |
| 5 | Rückgängig (⌘Z) | ✅ Position zurück, Redo-Stapel gefüllt |
| 6 | Automatisch sichern, Version steigt | ✅ Version 3 → 4 |
| 7 | Seite im Profil „jeder PC“ → Übertragung aufs Display | ✅ Gerätelog: Layout + 5 Schriften empfangen, „Layout … geladen (4 Widgets, 391 ms)“ |
| 8 | Theme gilt auch für die übrigen Tabs | ✅ Bildschirmfoto: Fußball-Tab im Theme „Glut“ |
| 9 | Bildschirmfoto vom echten Display im Editor | ✅ |
| 10 | Alle 37 Widget-Typen (je letzte Darstellung) werden gebaut | 🧪 37/37 ohne Fehler |
| 11 | Alle Widgets einfügen, gruppieren, kopieren/einfügen, Stil + Animation setzen, Undo, sichern, exportieren, löschen | 🧪 alles bestanden (39 Widgets gesichert) |
| 12 | Mac-App startet, öffnet eigenes Fenster | ✅ (Chrome-App-Fenster mit eigenem Profil) |
| 13 | Profile: genauester Eintrag gewinnt, leere Tabs erben | ✅ Code in `home_ui.cpp`; „jeder PC“ am Gerät geprüft. Mac/Windows-Einträge ⬜ |
| 14 | Prüfsumme bei der Übertragung | ✅ Fehler gefunden und behoben: Gerät las CRC > 2³¹ als 0 |

## Speicherung und Abgleich (`test_editor_sync.py`, Ablage-Tests)

| Test | Ergebnis |
|---|---|
| Speichern mit veralteter Version wird abgelehnt (zwei Fenster) | 🧪 „wurde inzwischen geändert“ – Editor bietet „als Kopie sichern“ |
| Beschädigte Datei → `.defekt` + letzte Sicherung | 🧪 |
| Ungültige Farbe, Widget außerhalb, unbekannte Stil-Option | 🧪 abgelehnt mit verständlicher Meldung |
| Import/Export, gleiche IDs werden Kopien | 🧪 |
| Theme in Benutzung kann nicht gelöscht werden | 🧪 |
| Mac → Display → Windows übernimmt Seite und Profil | 🧪 |
| Nur Windows ändert → Mac übernimmt | 🧪 |
| Beide ändern → nichts überschrieben, Kopie „(vom Display)“ + Hinweis | 🧪 |
| Ohne Display → lokal gesichert, „wartet auf Display“ | 🧪 |

## Sicherheit (gegen den laufenden Server)

| Test | Ergebnis |
|---|---|
| POST ohne `X-SportDesk` | ✅ 403 |
| Fremder Host-Kopf (DNS-Rebinding) | ✅ 403 |
| Fremder Origin | ✅ 403 |
| `../` in Pfaden (Seite und Schriften) | ✅ 404 |
| Fremde Option im Layout (`onclick`) | ✅ abgelehnt |
| Falsche Importdatei | ✅ abgelehnt |
| Unbekannter Widget-Typ | gewollt erlaubt (Display überspringt ihn, so bleiben neuere Layouts lesbar) |

## Noch offen / bitte selbst prüfen

- ⬜ **Windows:**
  - pclink mit Editor starten (`start_win.cmd`)
  - `install_windows.ps1`, Fenster öffnet in Edge
  - Seite gestalten und aufs Display bringen
  - Mac ↔ Windows mit echtem Gerät
- ⬜ Vorschau und Display direkt nebeneinander mit derselben Seite im Start-Tab.
  - Das Bildschirmfoto im Test zeigte den Fußball-Tab, weil der Befehl „Start-Tab zeigen“ erst danach eingebaut wurde.
  - Mit dem Knopf „Display“ jetzt prüfbar.
- ⬜ Seite „Ganzer Bildschirm“ am Gerät: Langes Drücken verlässt sie.
- ⬜ Animationen am Gerät, flüssig mit Schatten: Abspielen in der Vorschau funktioniert. Ruckeln am Gerät lässt sich nur dort beurteilen.
- ⬜ Display voll: Schriften passen nicht mehr → Meldung im Editor. Der Code prüft das, ausgelöst wurde es noch nicht.
- Hinweis: In einem verdeckten Browserfenster drosselt der Browser die Vorschau. Das betrifft nur die Anzeige, nicht das Speichern.

## Bestehende Funktionen nach dem Umbau

✅ Am Gerät geprüft:
- Fußball-Tab zeigt seine Inhalte
- pclink verbindet sich
- Claude-Werte, Cover und Hinweise kommen an

Die Kopfleiste (grünes Token-Plus) wurde nicht verändert.
