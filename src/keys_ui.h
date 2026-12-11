#pragma once
#include <lvgl.h>
// Shortcuts-Tab: Knoepfe, die der PC (tools/pclink/shortcuts.py) schickt. Antippen fuehrt die Aktion
// auf genau diesem PC aus; gedrueckt halten -> verschieben / loeschen. Die Liste lebt auf dem PC.
void keysui_create(lv_obj_t *parent);
void keysui_update();
void keysui_feed_layout();   // Shortcuts fuer frei gestaltete Seiten (lay_data)
