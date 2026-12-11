# SportDesk Studio – der visuelle Editor

Mit SportDesk Studio gestaltest du eigene Seiten für das Display, ähnlich wie Zifferblätter bei einer Smartwatch. Eine Seite erscheint am Display als Tab **Start**. Die übrigen Tabs (Fußball, MotoGP, PC, Claude, Shortcuts) bleiben, wie sie sind. Ein Theme färbt sie aber mit.

## Starten

| | |
|---|---|
| **Mac** | `~/Applications/SportDesk Studio.app` (im Launchpad/Spotlight). Neu bauen: `tools/editor/launch/make_mac_app.sh` |
| **Windows** | Einmal `tools/editor/launch/install_windows.ps1` ausführen (Rechtsklick › Mit PowerShell ausführen). Danach ist „SportDesk Studio“ im Startmenü und auf dem Desktop. |
| **Browser** | `http://127.0.0.1:47812/editor/` – geht nur auf dem eigenen PC |

Voraussetzung ist ein laufender **SportDesk Link** (pclink).

- Auf dem Mac richtet `tools/pclink/autostart_mac.sh install` den Autostart ein und kopiert den Editor mit. Nach Änderungen am Editor den Befehl erneut ausführen.
- Auf Windows startet `tools/pclink/start_win.cmd` pclink ohne Konsolenfenster.

Die App öffnet ein eigenes Fenster: unter Mac mit Chrome/Edge/Brave im App-Modus, sonst mit Safari; unter Windows mit Edge oder Chrome.

## Bedienung

- **Links:** Widgets (Bibliothek), Ebenen, Seiten, Profile, Themes.
- **Mitte:** die Vorschau. Sie ist dieselbe Layout-Engine wie im Display (LVGL als WebAssembly), mit den **echten Daten** des Displays. Ist das Display nicht verbunden, zeigen Werte „–“. Kopf- und Tab-Leiste sind schraffiert: Sie gehören zum Display, nicht zur Seite.
- **Rechts:** der Inspektor für das gewählte Widget. Ohne Auswahl zeigt er die Einstellungen der Seite.
- **Speichern** passiert automatisch 1,5 s nach der letzten Änderung. Danach geht die Seite aufs Display, wenn sie in einem Profil verwendet wird. Oben rechts steht der Abgleich-Status.
- **„Display“** holt ein echtes Bildschirmfoto vom Gerät zum Vergleich. Das Display wechselt dafür auf den Start-Tab.

### Tastenkürzel (⌘ am Mac = Strg unter Windows)

| Taste | Wirkung |
|---|---|
| ⌘Z / ⇧⌘Z (Strg+Y) | Rückgängig / Wiederholen (200 Schritte je Seite) |
| ⌘C / ⌘X / ⌘V / ⌘D | Kopieren, Ausschneiden, Einfügen (auch zwischen Seiten und Fenstern), Duplizieren |
| ⌘A, Esc | Alles auswählen, Auswahl aufheben |
| ⌘G / ⇧⌘G | Gruppieren (Container), Gruppe auflösen |
| ⌘] / ⌘[ (mit ⇧: ganz) | Nach vorne / nach hinten |
| Pfeiltasten (⇧ = 10 px) | Verschieben |
| Entf / ⌫ | Löschen |
| Leertaste | Animationen abspielen / stoppen |
| G, + / − / 0 | Raster, Zoom, Einpassen |
| ⌘S | Sofort sichern |
| ⇧-Klick, Rahmen ziehen | Mehrfachauswahl |
| Alt beim Ziehen | Ohne Fangen und ohne in einen Container zu fallen |
| ⇧ beim Größe ändern | Seitenverhältnis halten |

### Profile

Für jede Lage wählst du, welche Seite das Display zeigt und welche Tabs in welcher Reihenfolge:

- **ohne PC**
- **jeder PC**
- **Mac**
- **Windows**
- **ein bestimmter PC**

Das Display nimmt automatisch den genauesten passenden Eintrag: dieser PC → Mac/Windows → jeder PC → ohne PC. Ein leerer Eintrag übernimmt den allgemeineren.

## Abgleich mit mehreren PCs

Das Display ist der gemeinsame Stand.

- **Nur auf einem PC geändert:** Beim Verbinden übernimmt der andere PC die Änderung.
- **Auf beiden geändert:** Es wird **nichts überschrieben**. Die Fassung vom Display landet als Kopie „… (vom Display)“ in der Bibliothek, und der Editor zeigt einen Hinweis.
- **Profile:** Je Eintrag gilt der jüngere.
- **Ohne Display:** Es wird nur lokal gespeichert, übertragen wird beim nächsten Verbinden.

## Ablage

Alles liegt in `~/.sportdesk/editor/` (auch unter Windows im Benutzerordner):

- `layouts/`, `themes/`, `profiles.json`, `palettes.json`
- `backup/`: die letzten 20 Fassungen je Seite, Theme und Profil
- Eine beschädigte Datei wird zu `.defekt` umbenannt. Die letzte gute Sicherung wird automatisch geladen.
- Jede Datei hat eine Format-Version (`schema`). Ältere Formate werden beim Laden umgestellt. Eine Datei aus einer neueren Editor-Version wird abgelehnt statt falsch gelesen.

Import und Export laufen über eine `.sdlayout.json`-Datei (Seiten mit ihren Themes). Gleiche IDs werden beim Import als Kopie angelegt.

## Sicherheit

- Der Editor ist nur über 127.0.0.1 erreichbar.
- Geprüft werden Host, Origin und Kopfzeile. Die Seite hat eine strenge Content-Security-Policy.
- Ans Display geht **nur geprüftes JSON**: feste Schlüssel, Typen und Grenzen, kein Code. Unbekannte Widget-Typen überspringt das Display.
- Dateipfade am Display sind auf `/lay/*.json` und `/fonts/*.ttf` beschränkt.

## Ehrliche Grenzen

- **Schriften:** nur die mitgelieferten (OFL-Lizenz) – Inter, Roboto, Oswald, JetBrains Mono, Bebas Neue, Poppins, Montserrat – plus „System“ (eingebaute Bitmap-Schrift). Systemschriften des PCs gehen nicht, weil das Display sie nicht hat. Nur lateinische Zeichen und Symbole.
- **Speicher am Display:** 1,1 MB für Seiten und Schriften. Jede Schriftstärke kostet etwa 30 KB. Es werden nur die Schriften übertragen, die benutzte Seiten brauchen.
- **Effekte:**
  - Schatten und Verläufe kosten Rechenzeit am Display, deshalb sparsam einsetzen.
  - Weichzeichnen und Glas-Effekte bietet der Editor bewusst nicht an. Das Display schafft sie nicht flüssig.
- **Vorschau vs. Display:**
  - Die Pixel stimmen überein, weil es dieselbe Engine ist.
  - Kleine Unterschiede gibt es bei der Uhrzeit (Sekunden) und bei Tabs, die das Display gerade ausblendet (z. B. MotoGP ohne Termine).
- **Bilder:** In Seiten gibt es nur das Album-Cover der laufenden Musik. Eigene Bilder hochladen geht noch nicht.
- **Animationen:** Animationen beim Seitenwechsel laufen am Display beim Wechsel auf den Start-Tab. „Weniger Bewegung“ im Theme schaltet alle ab.
- **Windows:** Mit demselben Code gebaut, aber auf dem Mac entwickelt. Die Prüfliste steht in `Editor-Tests.md`.

## Für Entwickler

- Vorschau-Engine neu bauen (braucht Emscripten): `tools/editor/preview/build.sh`. Die Engine-Quellen liegen in `src/lay/` (dieselben wie in der Firmware).
- Symbole für die Editor-Oberfläche: `tools/editor/preview/make_ui_icons.py` (fontTools).
- Test des Abgleichs: `python3 tools/pclink/test_editor_sync.py`.
