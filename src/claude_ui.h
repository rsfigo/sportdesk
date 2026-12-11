#pragma once
#include <Arduino.h>
#include <lvgl.h>

void clui_create(lv_obj_t *parent);   // Claude-Ansicht (Verbrauch, Sessions, Agents) aufbauen
void clui_update();                   // regelmaessig aufrufen, solange sichtbar
bool clui_waiting();
void clui_feed_layout();                 // Werte fuer frei gestaltete Seiten (lay_data)                  // eine Session wartet auf Genehmigung (fuer die Navigation)
String clui_total_text();
uint64_t clui_total_delta_take();
String clui_grouped(uint64_t n);           // "1.234.567"          // seit dem letzten Aufruf neu dazugezaehlte Tokens (0 = nichts Neues)             // Gesamt-Tokens "4.506.958.258" (animiert), leer = noch unbekannt
