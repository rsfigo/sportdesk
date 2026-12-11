# SportDesk Editor – Analyse und Plan

Stand: 11.12.2026. Grundlage: der bestehende Code (Firmware `src/`, Begleitprogramm `tools/pclink`).

## 1. Was heute da ist (Analyse)

| Bereich | Ist-Zustand | Folge für den Editor |
|---|---|---|
| Darstellung | ESP32-S3, 480×272, LVGL 9 in C++. Jede Ansicht (Fußball, MotoGP, PC, Claude, Shortcuts) baut ihre Objekte fest im Code (`*_ui.cpp`), Positionen und Farben sind Konstanten. | Es gibt noch kein Layout-System. Es muss in der Firmware neu entstehen. |
| Farben | `theme.h`: Farben als `#define` (zur Übersetzungszeit fest). | Für Themes werden daraus Laufzeitwerte. |
| Schriften | Montserrat Medium/Bold als **Bitmap-Schriften** in 14/18/24 px, Ziffern 34 px, Uhr 96 px, plus FontAwesome-Symbole (`tools/make_fonts.py`). | Beliebige Schriftart/-größe geht nur, wenn sie als Bitmap erzeugt und ans Display geschickt wird (siehe 4.3). |
| Verbindung PC ↔ Display | USB-Seriell, Zeilen `#J{json}`, Bilder in Stücken (`img`), Herzschlag alle 2 s; PC-Erkennung mit Name und OS (`pc`). | Wird für die Layout-Übertragung wiederverwendet, kein zweiter Kanal nötig. |
| Datenquellen | Display selbst: Uhrzeit, Fußball (ESPN), MotoGP (offizielle API), WLAN. Vom PC: CPU/RAM/…, Musik + Cover, Claude-Tokens/Limits/Sitzungen, Shortcuts, Benachrichtigungen. Wetter: **gibt es nicht**. | Widgets entstehen nur für diese Quellen. Kein Wetter-Widget. |
| Modi | Eigenständig (nur Strom) vs. PC verbunden, automatisch erkannt; Tabs blenden sich danach ein/aus. | Profile pro Modus/PC hängen sich an diese Erkennung. |
| Speicher am Display | 4 MB Flash: eine 3,9-MB-App-Partition (zu ~48 % belegt), 20 KB NVS. Kein Dateisystem. 8 MB PSRAM, davon 2 MB für LVGL. | Für Layouts + Schriften am Gerät braucht es ein Dateisystem (siehe 4.4). |
| Bestehende PC-App | Shortcut-Editor als lokale Web-App in pclink (127.0.0.1, Host/Origin-Prüfung), läuft auf Mac und Windows mit demselben Code. | Das Muster ist auf beiden Systemen erprobt. |

## 2. Wichtigste Entscheidungen

### 2.1 Editor-Technik: lokale Web-App in pclink, optional im eigenen Fenster
- pclink läuft ohnehin auf Mac und Windows und hat die Verbindung zum Display. Der Editor wird eine zweite lokale Seite neben dem Shortcut-Editor.
- Gleicher Code auf beiden Systemen, keine zweite App, kein Installer-Zwang. Ein eigenes App-Fenster kommt über `pywebview` (nutzt WebKit auf dem Mac, WebView2 unter Windows).
- Electron/Tauri: verworfen. Beide brächten eine neue Werkzeugkette (Node/Rust), einen eigenen Installer und eine zweite Verbindung zum Display, die mit pclink um den USB-Port streiten würde.

### 2.2 Vorschau = derselbe Renderer wie am Display
Die Forderung „kein Mockup mit eigenen Regeln“ ist nur mit demselben Code sicher erfüllbar:
- Der neue Layout-Renderer der Firmware (C++/LVGL, siehe 3) wird zusätzlich mit Emscripten nach **WebAssembly** übersetzt. Mitübersetzt werden dieselben Schriftdateien und Farben.
- Die Vorschau im Editor zeichnet also Pixel für Pixel wie das Display. Auswahlrahmen und Griffe liegen als HTML-Schicht darüber.
- Das fertige `.wasm` liegt im Repo, Windows braucht keinen Compiler. Emscripten wird nur zum Bauen benötigt (`brew install emscripten`).
- Zusätzlich: Knopf „Echtes Display“ holt einen Screenshot vom Gerät (`lv_snapshot`, 255 KB) zum Vergleich.

### 2.3 Umfang der Anpassung
- **Neu und frei gestaltbar:** Layout-Seiten („Zifferblätter“) aus Widgets, je Profil (eigenständig / Mac / Windows / einzelner PC). Sie werden ein eigener Tab „Start“, die Startansicht.
- **Bestehende Tabs** (Fußball-Liste, Spielansicht, MotoGP, Claude, PC, Shortcuts) bleiben funktional wie sie sind, bekommen aber das **Theme** (Farben, Rundungen, Akzente) und lassen sich pro Profil ein-/ausblenden und umsortieren.
- Die komplexen Ansichten in Einzel-Widgets zerlegen wäre ein Neubau der ganzen Oberfläche mit hohem Risiko, Funktionen zu verlieren. Stattdessen gibt es ihre Inhalte als Widgets (Spielstand, nächstes Rennen, Token-Zähler, Limits, Musik …) für die freien Seiten.

## 3. Architektur

```
Editor (Browser/Fenster)  ──HTTP/WebSocket 127.0.0.1──  pclink  ──USB #J──  Display
  ├ Vorschau: layout.wasm (gleicher C++-Renderer)          ├ Ablage ~/.sportdesk/layouts/   ├ LittleFS: /layouts, /fonts
  ├ Bibliothek, Inspektor, Undo/Redo                       ├ Versionen, Backups, Migration  ├ Renderer + Widget-Registry
  └ Live-Daten über pclink (echte Werte)                   └ Sync-Warteschlange             └ Datenquellen-Bindung
```

### 3.1 Layout-Format (versioniert, JSON)
```json
{ "schema": 1, "id": "…", "name": "Minimal", "rev": 12, "updated": "2026-12-11T13:00:00Z",
  "theme": "nacht", "mode": "free|grid", "grid": 8,
  "widgets": [ { "id": "w1", "type": "claude.tokens_today", "view": "number",
                 "x": 16, "y": 48, "w": 220, "h": 90, "z": 1,
                 "style": { "bg": "#1C2233", "radius": 12, "font": "bold-34", "color": "#F0F0F5", … },
                 "anim": { "enter": "fade", "number": "smooth", "ms": 700 } } ] }
```
Profile: `{ "standalone": "layoutId", "mac": …, "windows": …, "pc:MacBook Air von Fabio": … }`.

### 3.2 Widget-Schema und Registry
Jedes Widget meldet: Typ, Datenquelle, **Datentyp** (number, percent, text, image, media, bool, time, series, events), erlaubte Darstellungen, Mindest-/Standardgröße und welche Stiloptionen gelten. Der Inspektor baut sich daraus; es gibt keine Sonderfälle im Editor.

Datentyp → Darstellungen:

| Datentyp | Darstellungen |
|---|---|
| number | große Zahl, Zahl + Beschriftung |
| percent | Zahl, Balken, Ring, Verlauf |
| series | Linie, Balken |
| media | Cover + Titel, Steuerknöpfe |
| time | Digital, groß, mit Datum |
| events | Karten, Zeitleiste |
| bool/status | Punkt, Text |

Erste Widget-Liste, alle mit echten Daten:
- **Zeit:** Uhr, Datum.
- **PC:** CPU-Last und -Temperatur, GPU-Last/-Temperatur, VRAM, RAM, Laufwerke, Netz ↓/↑, Laufzeit, Internet erreichbar. Genau das, was `system.py` heute liefert; fehlt ein Wert auf einem PC (z. B. keine GPU-Temperatur), zeigt das Widget „–“ statt einer Zahl.
- **Musik:** Cover, Titel/Interpret, Steuerung.
- **Claude:** Tokens heute, Gesamt, 5-h-/Wochenlimit, aktive Sitzungen.
- **Fußball:** Spielstand eines festgepinnten/Live-Spiels, nächste Spiele.
- **MotoGP:** nächstes Rennen + Countdown, Live-Position.
- **System:** WLAN, PC-Verbindung.
- **Shortcut-Knopf.**
- **Text/Form:** statischer Text, Fläche, Trennlinie.

### 3.3 Synchronisation
- pclink ist die Quelle der Wahrheit am PC. Jede gespeicherte Änderung erhöht `rev` und bekommt einen Zeitstempel.
- Beim Verbinden vergleicht pclink `rev`/Prüfsumme mit dem Gerät und sendet nur, was neuer ist. Bei einem Konflikt (Gerät hat einen anderen Stand mit höherer `rev`) zeigt der Editor beide Stände und fragt.
- Übertragung in Stücken mit Prüfsumme. Das Gerät schreibt in eine Temp-Datei und benennt erst nach vollständigem Empfang um. Eine abgebrochene Übertragung lässt das alte Layout also intakt.
- Ohne Display: Bearbeiten geht trotzdem, der Editor zeigt „wartet auf Display“.

### 3.4 Ablage und Sicherheit
- `~/.sportdesk/layouts/*.json`, `themes/*.json`, `profiles.json`.
- Vor jedem Überschreiben eine Kopie nach `backup/` (die letzten 20).
- Defekte Datei → `.defekt`, letzte gute Kopie wird geladen.
- Schema-Version mit Migrationsfunktionen.
- Import/Export als `.sdlayout` (JSON), wird beim Import vollständig geprüft.
- Am Gerät: nur geprüfte JSON-Daten. Kein Code, keine Skripte; unbekannte Widget-Typen werden ausgelassen.

## 4. Grenzen der Hardware (ehrlich)

1. **Unschärfe (Blur), weiche Schatten großer Flächen, viele gleichzeitige Animationen:** LVGL rechnet in Software auf einem 240-MHz-Kern. Blur bietet LVGL 9 nicht an. Schatten und Transparenz gehen, kosten aber Bildrate. Der Editor zeigt eine Leistungsanzeige und begrenzt Schattenbreite und gleichzeitige Animationen.
2. **Verläufe:** gehen (zweifarbig, horizontal/vertikal). Mehrstufige Verläufe nicht.
3. **Schriften:** Auswahl aus Schriften, die mit dem Editor mitgeliefert werden (offene Lizenzen, z. B. Montserrat, Inter, Roboto, JetBrains Mono, Oswald). Systemschriften scheiden aus: Mac und Windows haben verschiedene, und das Ergebnis wäre je nach PC anders. Größe und Stärke frei. pclink rendert daraus Bitmap-Schriften nur mit den benötigten Zeichen und schickt sie ans Gerät. Zeichenabstand und Zeilenhöhe gehen. Textschatten nur einfach (versetzte Kopie).
4. **Speicher am Gerät:** Neue Partitionstabelle: App 2,75 MB (genutzt ~1,9 MB), dazu ein 1,1-MB-LittleFS für Layouts und Schriften. NVS bleibt an derselben Stelle, WLAN/Touch/Einstellungen bleiben erhalten. Einmalig ein vollständiges Flashen per USB.
5. **Hover-Effekte:** Das Display hat Touch, kein „Hover“. Es gibt stattdessen „gedrückt“.
6. **Windows-Test:** kann ich hier nicht ausführen. Der Code ist plattformneutral (Python + Browser). Ich liefere eine Prüfliste für Windows und teste alles andere auf dem Mac und am echten Display.
7. **Ausrichtung:** Das Panel ist fest quer verbaut. Hochformat wäre per LVGL-Rotation möglich, ist aber nicht Teil des ersten Ausbaus.

## 5. Phasen

| Phase | Inhalt | Prüfbar durch |
|---|---|---|
| 1 | Analyse + dieser Plan | – |
| 2 | Firmware: LittleFS + Partition, Laufzeit-Theme statt `#define`, Layout-Renderer + Widget-Registry, Datenbindung, Empfang `lay`/`font`, Tab „Start“, Screenshot-Befehl | Layout-JSON per Hand senden, Display zeigt es; Screenshot vergleichen |
| 3 | pclink: Ablage, Versionen, Backup, Migration, Sync-Warteschlange, Konflikterkennung, Live-Daten-Schnittstelle | Unit-Tests in Temp-HOME; Trennen/Verbinden |
| 4 | WASM-Build des Renderers, Editor-Oberfläche: Vorschau, Bibliothek, Drag & Drop, Größe, Raster/Hilfslinien, Ebenen, Undo/Redo, Mehrfachauswahl, Kopieren, Tastenkürzel | Bedienung im Browser-Fenster |
| 5 | Inspektor: Farben (Picker, HEX/RGB, Paletten, Verläufe), Typografie, Formen, Animationen, Themes (anlegen/kopieren/importieren) | Jede Option am echten Display sichtbar |
| 6 | Profile je Modus/PC, Tabs pro Profil, App-Fenster (pywebview), Autostart | Modus wechseln → richtiges Layout |
| 7 | Gesamttest (Liste aus dem Auftrag, Punkte 1–17 + Randfälle), Windows-Prüfliste | Protokoll in `docs/Editor-Tests.md` |

Jede Phase endet mit einem lauffähigen Stand: Firmware gebaut und geflasht, bestehende Funktionen weiter geprüft (Fußball, MotoGP, PC, Claude, Shortcuts, Benachrichtigungen, Genehmigungen).
