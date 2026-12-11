#pragma once
#include <lvgl.h>

void pcui_create(lv_obj_t *parent);   // PC-Ansicht (Musik + System) in einem Container aufbauen
void pcui_update();                   // regelmaessig aufrufen, solange sichtbar
void pcui_show_music();               // direkt zur Musikansicht wechseln
