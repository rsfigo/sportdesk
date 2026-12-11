#pragma once
// Tab "Start": frei gestaltete Seite aus dem Editor (tools/editor). Welche Seite erscheint, haengt vom
// Profil ab: eigenstaendig, bestimmter PC, Mac/Windows. Dateien liegen im Display-Speicher (store.h).
#include <Arduino.h>
#include <lvgl.h>

void home_begin();                         // vor dem Aufbau der Oberflaeche: Theme laden, Engine einrichten
void home_create(lv_obj_t *content, lv_obj_t *screen);   // Inhaltsbereich + Bildschirm (fuer Vollbild-Layouts)
void home_update(bool visible);            // jede Schleife
bool home_available();                     // gibt es fuer die aktuelle Lage ein Layout?
bool home_fullscreen();                    // Layout deckt Kopf- und Tab-Leiste ab
// Tabs des aktuellen Profils in gewuenschter Reihenfolge ("home","football",...), leer = Standard
const std::vector<String> &home_tabs();
uint32_t home_version();                   // aendert sich, wenn Profil/Tabs/Layout wechseln
void home_set_exit(void (*fn)());          // Vollbild verlassen (lange druecken)
