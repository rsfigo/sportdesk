#pragma once
#include <Arduino_GFX_Library.h>

extern Arduino_GFX *gfx;

bool display_init();                        // Display + Hintergrundbeleuchtung
void display_set_brightness(uint8_t pct);   // 0..100 %
void lvgl_init();                           // LVGL mit Display und Touch verbinden
