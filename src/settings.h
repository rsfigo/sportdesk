#pragma once
#include <Arduino.h>

enum AppMode : uint8_t { MODE_FOOTBALL = 0, MODE_MOTOGP = 1, MODE_PC = 2, MODE_CLAUDE = 3, MODE_KEYS = 4, MODE_HOME = 5 };

struct Settings {
  String tzName = "Europe/Zurich";                     // Anzeigename
  String tz = "CET-1CEST,M3.5.0,M10.5.0/3";           // POSIX-Zeitzone
  uint8_t brightness = 80;                              // Helligkeit tagsueber (%)
  bool nightEnabled = false;
  uint8_t nightStart = 22, nightEnd = 7;                // Stunden
  uint8_t nightBrightness = 10;                         // Helligkeit nachts (%)
  uint8_t mode = MODE_FOOTBALL;
  uint8_t saverMin = 10;                                // Uhr-Bildschirmschoner nach X min ohne Touch (0 = aus)
};

extern Settings cfg;
extern volatile bool g_settingsChanged;     // Web-Seite hat Einstellungen geaendert
extern volatile bool g_requestCalibration;  // Web-Seite will Touch-Kalibrierung

void settings_load();
void settings_save();
void settings_apply();              // Zeitzone + Helligkeit anwenden
uint8_t settings_current_brightness();

struct TzOption { const char *name; const char *posix; };
extern const TzOption TZ_OPTIONS[];
extern const size_t TZ_OPTION_COUNT;
