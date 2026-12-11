#pragma once
#include <Arduino.h>
#include <lvgl.h>

void fbui_create(lv_obj_t *parent);   // Fussball-Ansicht in einem Container aufbauen
void fbui_update();                   // regelmaessig aufrufen, solange sichtbar
void fbui_open_match(const String &id);   // Match-Ansicht eines Spiels oeffnen (z.B. aus einer Benachrichtigung)
