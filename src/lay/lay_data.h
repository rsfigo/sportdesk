#pragma once
// Datenquellen fuer Layout-Widgets: ein Schluessel-Wert-Speicher.
// Die Firmware fuellt ihn aus ihren Modulen (lay_bridge.cpp), die Editor-Vorschau (WebAssembly) aus echten
// Werten, die pclink liefert. Widgets lesen nur von hier - so rendern Display und Vorschau identisch.
// Ohne Arduino-Abhaengigkeiten (wird auch mit Emscripten gebaut).
#include <stdint.h>
#include <string>
#include <vector>

enum LayType : uint8_t { LT_NONE = 0, LT_NUM, LT_PCT, LT_TEXT, LT_BOOL, LT_SERIES, LT_IMAGE };

struct LayVal {
  uint8_t type = LT_NONE;
  double num = 0;              // Zahl, Prozent (0..100), bool (0/1)
  double num2 = 0;             // Zusatzwert, z.B. Sekunden bis Reset, Gesamtwert
  std::string text, text2;     // Text bzw. formatierter Wert + Zusatztext ("12,3 / 16 GB")
  std::vector<float> series;   // Verlauf, aeltester zuerst
  uint32_t img = 0;            // Bild-ID (Cover)
  uint32_t ver = 0;            // aendert sich bei jedem neuen Wert
};

const LayVal *lay_get(const char *key);   // nullptr = Quelle (gerade) nicht verfuegbar
void lay_set_num(const char *key, double v, const std::string &text = "", const std::string &text2 = "",
                 double num2 = 0);
void lay_set_pct(const char *key, double pct, const std::string &text2 = "", double num2 = 0);
void lay_set_text(const char *key, const std::string &t, const std::string &t2 = "");
void lay_set_bool(const char *key, bool b, const std::string &text = "");
void lay_set_series(const char *key, const float *v, int n, const std::string &text = "");
void lay_set_image(const char *key, uint32_t id, const std::string &text = "", const std::string &text2 = "");
void lay_unset(const char *key);                 // Quelle weg (z.B. PC getrennt)
void lay_unset_prefix(const char *prefix);       // alle Schluessel mit diesem Anfang
uint32_t lay_data_version();                     // aendert sich bei jeder Aenderung
// alle Werte durchgehen (Editor-Vorschau bekommt so dieselben Daten wie das Display)
void lay_each(void (*fn)(const std::string &key, const LayVal &v, void *ctx), void *ctx);

// Hilfen fuer Zahlen im deutschen Format
std::string lay_grouped(uint64_t n);             // 4.506.958.258
std::string lay_fmt(double v, int decimals);     // 12,3
std::string lay_duration(int64_t secs);          // 2 h 05 min / 3 T 18 h / 45 s
std::string lay_rate(double bytesPerSec);        // 12,4 MB/s
