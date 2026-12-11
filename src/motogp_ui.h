#pragma once
#include <lvgl.h>

void gpui_create(lv_obj_t *parent);   // MotoGP-Ansicht in einem Container aufbauen
void gpui_update();                   // regelmaessig aufrufen, solange sichtbar
