#pragma once
// Layout-Engine: baut eine frei gestaltete Seite ("Zifferblatt") aus einer JSON-Beschreibung.
// Laeuft identisch auf dem Display und als WebAssembly in der Editor-Vorschau.
#include <lvgl.h>
#include <stddef.h>
#include <stdint.h>
#include <string>

struct LayHost {
  // TTF-Daten einer Schrift ("Inter-Bold"); false = nicht vorhanden -> eingebaute Schrift
  bool (*font_data)(const char *name, const void **data, size_t *len) = nullptr;
  // Bild zu einer ID (lv_image_dsc_t*), nullptr = (noch) nicht da
  const void *(*image)(uint32_t id) = nullptr;
  // Aktion aus einem Widget: ("media","pp") ("sc","<id>") ("tab","claude")
  void (*action)(const char *kind, const char *arg) = nullptr;
  // aktuelle Zeit (Unix-Sekunden), 0 = unbekannt
  int64_t (*now)() = nullptr;
  // eingebaute Bitmap-Schriften (14/18/24 mit Symbolen) - Rueckfall, wenn keine TTF vorhanden ist
  const lv_font_t *builtin14 = nullptr, *builtin18 = nullptr, *builtin24 = nullptr;
};

void lay_init(const LayHost &host);
// Layout bauen (ersetzt das vorige). parent: Inhaltsbereich. err: Grund bei false.
bool lay_load(lv_obj_t *parent, const char *json, size_t len, std::string *err);
void lay_clear();
void lay_tick();                        // regelmaessig aufrufen (Datenbindung, Uhr, Countdown)
bool lay_loaded();
const char *lay_area();                 // "content" (zwischen Kopf- und Tab-Leiste) | "full"
const char *lay_catalog_json();         // Widget-Katalog fuer den Editor
void lay_fonts_flush();                 // TTF-Schriften neu laden (nach Empfang neuer Schriftdateien)
int lay_widget_count();
// Tatsaechliche Lage aller Widgets (Bildschirmkoordinaten) fuer Auswahlrahmen im Editor:
// [{"id":"w1","x":..,"y":..,"w":..,"h":..},...]
std::string lay_geometry_json();
// Editor: beim Bearbeiten keine Ein-/Aus-/Dauer-Animationen (sonst blinkt jede Aenderung); "Abspielen" schaltet sie an
void lay_set_editing(bool editing);
