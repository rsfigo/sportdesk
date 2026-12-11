<div align="center">

<img src="tools/editor/launch/studio.png" width="96" alt="">

# SportDesk

**Ein Schreibtisch-Display für Fußball, MotoGP, PC-Werte, Musik und Claude Code – mit eigenem visuellen Editor.**

ESP32-S3 · Guition JC4827W543R (4,3″, 480 × 272) · LVGL 9 · macOS & Windows

</div>

<p align="center">
  <img src="docs/img/display-claude-seite.png" width="32%" alt="Seite mit Claude-Token-Zählern">
  <img src="docs/img/display-pcmonitor.png" width="32%" alt="Seite mit CPU-, RAM- und GPU-Ringen und Netzwerk-Verlauf">
  <img src="docs/img/display-minimal.png" width="32%" alt="Minimale Seite mit großer Uhr">
</p>
<p align="center"><sub>Echte Bildschirmfotos vom Gerät – drei Seiten, gestaltet im Editor.</sub></p>

---

## Was es kann

| | |
|---|---|
| ⚽ **Fußball** | Live-Spiele und Ergebnisse der großen Ligen, angeheftete Spiele, Lieblingsteams |
| 🏍️ **MotoGP** | Nächste Session mit Countdown |
| 🖥️ **PC** | CPU, GPU, RAM, VRAM, Laufwerke, Netzwerk mit Verlauf, aktives Fenster |
| 🎵 **Musik** | Titel, Cover und Steuerung (Spotify, Apple Music, Windows-Medien) |
| 🤖 **Claude Code** | Tokens heute, aktive Sitzungen, 5-h- und Wochen-Limit, großer Hinweis „Claude wartet auf dich“, Freigaben direkt am Display |
| ⌨️ **Shortcuts** | Eigene Knöpfe, die am PC Programme, Tastenkürzel oder Befehle auslösen |
| 🎨 **SportDesk Studio** | Visueller Editor für eigene Seiten, Themes und Profile – siehe unten |

## SportDesk Studio

<img src="docs/img/editor.png" alt="SportDesk Studio: Widget-Bibliothek links, Live-Vorschau des Displays in der Mitte, Inspektor rechts">

Seiten gestalten wie Zifferblätter einer Smartwatch:

- **Echte Vorschau.** In der Mitte läuft dieselbe Layout-Engine wie auf dem Display, als WebAssembly kompiliert. Sie zeigt die Live-Daten des Geräts, so siehst du genau das, was das Display zeigen wird.
- **37 Widgets** in mehreren Darstellungen (Zahl, Balken, Ring, Verlauf, Karte …): Uhr, PC-Werte, Musik, Claude, Fußball, MotoGP, Shortcut-Knöpfe, Text, Formen, Symbole und Container.
- **Gestalten:** Farben (mit Theme-Farben, die sich anpassen), Verläufe, Rahmen, Schatten, 7 Schriftarten, Animationen beim Erscheinen, dauerhaft oder bei Wertänderung.
- **Arbeiten wie in einem Design-Programm:** Ziehen mit Fanglinien, Raster, Ebenen, Mehrfachauswahl, Kopieren/Einfügen, Rückgängig.
- **Profile:** eigene Seite und Tab-Reihenfolge je Lage – ohne PC, Mac, Windows oder ein bestimmter PC. Das Display wechselt von selbst.
- **Mehrere PCs, nichts geht verloren.** Wurde dieselbe Seite auf zwei PCs geändert, bleiben beide Fassungen erhalten. Automatische Sicherungen, Import/Export.
- **Sicher:** nur auf `127.0.0.1` erreichbar. Ans Display geht nur geprüftes JSON, nie Code.

Mehr dazu: [docs/Editor.md](docs/Editor.md) · Testbericht: [docs/Editor-Tests.md](docs/Editor-Tests.md)

## Loslegen

### Was du brauchst

- **Guition JC4827W543R**: ESP32-S3 N4R8, 4,3″ NV3041A, **resistiver** Touch (XPT2046). Die Variante mit kapazitivem Touch („C“) braucht andere Treiber.
- USB-C-Kabel mit Datenleitungen
- [PlatformIO](https://platformio.org/) (VS-Code-Erweiterung oder `pip install platformio`)
- Python 3.12 für pclink, am Mac am einfachsten mit [uv](https://docs.astral.sh/uv/)

### 1. Firmware flashen

```bash
git clone https://github.com/rsfigo/sportdesk.git
cd sportdesk
pio run -t upload
```

Der erste Build lädt die Plattform herunter (Arduino-Core 3.3.13, fest eingestellt) und dauert einige Minuten. Der Port wird automatisch gefunden.

> **Windows:** einmalig `setx PLATFORMIO_CORE_DIR C:\pio` ausführen und ein neues Terminal öffnen. Sonst sprengt das Arduino-Paket die 260-Zeichen-Grenze für Pfade.

### 2. WLAN einrichten

Beim ersten Start öffnet das Display den Hotspot **SportDesk-Setup**. Verbinde dich damit (Handy oder Laptop) und wähle dein WLAN. Weitere Einstellungen findest du danach unter `http://sportdesk.local`.

### 3. PC-Begleiter (pclink) starten

pclink verbindet PC und Display über USB. Es liefert PC-Werte, Musik, Claude-Daten und Shortcuts und stellt den Editor bereit.

**Mac:** startet automatisch bei jeder Anmeldung.

```bash
tools/pclink/autostart_mac.sh install
```

**Windows:** Doppelklick auf **`Windows-Einrichtung.cmd`**. Das richtet Python-Pakete, Autostart, SportDesk Studio und Claude Code in einem Durchgang ein. Details: [docs/Windows-Checkliste.md](docs/Windows-Checkliste.md).

### 4. Editor öffnen

- **Mac:** `tools/editor/launch/make_mac_app.sh` baut **SportDesk Studio.app** in `~/Applications`.
- **Windows:** legt die Einrichtung schon an (Startmenü und Desktop).
- **Oder im Browser:** <http://127.0.0.1:47812/editor/>

### Optional: Claude Code

```bash
python3 tools/pclink/claude_setup.py
```

Das richtet die Hooks ein. Die Abo-Limits (5 h, Woche) holt pclink selbst: Ist der Stand älter als 10 Minuten und wurde Claude gerade benutzt, stellt es eine winzige Anfrage über die offizielle `claude`-Kommandozeile (kleinstes Modell, ohne Werkzeuge, zählt minimal aufs Limit). Abschalten: Datei `~/.sportdesk/limits_off` anlegen. Freigaben direkt am Display schaltest du bewusst selbst ein (`--approvals`); `--remove` entfernt alles wieder.

## Aufbau

```
src/              Firmware (C++, LVGL)
  lay/            Layout-Engine – dieselben Quellen laufen in der Firmware und im Editor (WebAssembly)
include/          Pins, LVGL-Konfiguration, Schriften
tools/pclink/     PC-Begleiter (Python): USB-Verbindung, PC-Werte, Musik, Claude, Shortcuts, Editor-Server
tools/editor/     SportDesk Studio (HTML/JS/CSS + preview.wasm), Schriften, App-Starter
docs/             Anleitungen und Pläne (deutsch)
```

## Mitmachen

1. Repository **forken**, einen Branch anlegen und die Änderung machen.
2. Firmware bauen (`pio run`) und am Gerät prüfen. Bei Änderungen am Abgleich zusätzlich `python3 tools/pclink/test_editor_sync.py` laufen lassen.
3. **Pull Request** stellen, mit kurzer Beschreibung und am besten einem Foto vom Display.

Wichtig:

- **Engine:** Änderungen an `src/lay/` betreffen Display *und* Editor. Danach `tools/editor/preview/build.sh` ausführen (braucht [Emscripten](https://emscripten.org/)) und `preview.js`/`preview.wasm` mit committen.
- **Mac und Windows:** Mac und Windows müssen beide funktionieren. Für Windows gibt es eine Prüfliste in [docs/Windows-Checkliste.md](docs/Windows-Checkliste.md).
- **Keine privaten Daten committen:** keine Logs, keine WLAN-Daten. Die `.gitignore` schließt Logs und Build-Ordner bereits aus.

## Lizenzen

Die mitgelieferten Schriften (Inter, Roboto, Oswald, JetBrains Mono, Bebas Neue, Poppins, Montserrat) stehen unter der [SIL Open Font License](tools/editor/fonts/OFL.txt). Die Symbole stammen aus Font Awesome Free. Verwendete Bibliotheken: LVGL, Arduino_GFX, XPT2046_Touchscreen, WiFiManager, ArduinoJson – jeweils unter ihren eigenen Lizenzen.
