#pragma once
// Farb-Theme zur Laufzeit. Die bestehenden Ansichten nutzen es ueber die COL_*-Namen aus theme.h,
// die Layout-Widgets ueber Farbverweise wie "@accent". Ohne Arduino-Abhaengigkeiten.
#include <lvgl.h>
#include <string>

struct LayTheme {
  lv_color_t bg, panel, panel2, panel3, text, dim;
  lv_color_t accent, live, warn, err, pin;
  lv_color_t fb, gp, pc, claude, discord, keys;
  int radius = 12;            // Standard-Rundung fuer neue Widgets
  std::string font = "Montserrat";
  bool reduceMotion = false;  // Animationen auf ein Minimum
};

extern LayTheme g_theme;
void lay_theme_defaults(LayTheme &t);
// "@accent" / "#RRGGBB" / "#RGB" -> Farbe. false = unbekannt (Farbe bleibt unveraendert).
bool lay_color(const char *s, lv_color_t &out);
// Theme aus JSON (Objekt {"colors":{...},"radius":..,"font":..,"reduceMotion":..}); fehlende Werte bleiben Standard.
bool lay_theme_from_json(const char *json, size_t len, LayTheme &out);
// Neues Theme uebernehmen und alle vorhandenen Objekte umfaerben (alte Theme-Farbe -> neue).
void lay_theme_apply(const LayTheme &nt);
