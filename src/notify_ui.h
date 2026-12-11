#pragma once
// Benachrichtigungs-Stapel oben rechts (ueber allen Bildschirmen, unterhalb der Tab-Leisten).
// Max. 3 gleichzeitig, neueste oben; verschwinden nach durMs, Antippen = schliessen (+ optional onTap).
#include <Arduino.h>
#include <lvgl.h>

struct Notify {
  String key;                     // gleiche key ersetzt eine noch sichtbare Meldung (z.B. pro Claude-Session)
  String title, text, sub;        // sub: klein rechts oben (Server/Kanal, Projekt ...)
  lv_color_t color = lv_color_hex(0x3A8DFF);
  const char *icon = "";          // Symbol, falls kein Bild
  uint32_t imgId = 0;             // Bild vom PC (pclink_image), z.B. Profilbild
  uint32_t durMs = 7000;
  void (*onTap)(const String &arg) = nullptr;   // zusaetzlich zum Schliessen
  String arg;                     // wird an onTap uebergeben (z.B. Spiel-ID)
};

void notify_push(const Notify &n);
bool notify_update(const Notify &n);   // nur Text einer noch sichtbaren Meldung (gleiche key) ersetzen
void notify_loop();               // im ui_update() aufrufen
void notify_begin();              // Nachrichten "ntf" vom PC annehmen
void notify_set_claude_action(void (*fn)(const String &));   // Antippen einer Claude-Meldung -> Claude-Tab
