# SportDesk

Firmware and PC companion for the **Guition JC4827W543** (ESP32-S3, 4.3″ 480×272, LVGL 9) – a desk display for football, MotoGP, PC stats, music, Claude Code usage and shortcuts, plus **SportDesk Studio**, a visual editor for custom display pages.

| Part | Where | |
|---|---|---|
| Firmware | `src/`, `include/`, `platformio.ini` | PlatformIO (pioarduino, Arduino core 3, LVGL 9.6) |
| PC link | `tools/pclink/` | Python, macOS + Windows, talks to the display over USB |
| Editor | `tools/editor/` | Web app served by pclink on 127.0.0.1:47812, live preview = same layout engine compiled to WebAssembly |

Docs (German): [Editor](docs/Editor.md) · [Editor tests](docs/Editor-Tests.md) · [Windows checklist](docs/Windows-Checkliste.md)

Bundled fonts are under the SIL Open Font License (`tools/editor/fonts/OFL.txt`); icons from Font Awesome Free.
