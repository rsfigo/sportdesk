#pragma once

void ui_init();     // alle Bildschirme anlegen
void ui_update();   // regelmaessig aufrufen (Uhr, WLAN-Status, Bildschirmwechsel)
void ui_show_mode(int mode);
bool ui_show_tab(const char *key);   // Tab per Name zeigen ("home", "football", ...); false = unbekannt/nicht verfuegbar
   // Hauptbildschirm mit diesem Modus zeigen (z.B. aus einer Benachrichtigung)

