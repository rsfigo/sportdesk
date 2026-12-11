#pragma once
#include <Arduino.h>

void touch_init();                         // XPT2046 starten, Kalibrierung laden
bool touch_calibrated();
void touch_calibrate();                    // blockierend, zeichnet direkt aufs Display
bool touch_read(int16_t &x, int16_t &y);   // kalibrierte Bildschirmkoordinaten
