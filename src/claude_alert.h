#pragma once
// Grosser Claude-Hinweis: pulsierender Rahmen um den ganzen Bildschirm + Karte in der Mitte.
// Fuer "Claude wartet auf dich", "Claude ist fertig" und Fehler - auch von weitem gut zu sehen.
#include <Arduino.h>

enum ClAlertKind { CLA_WAIT, CLA_DONE, CLA_ERR };

// key: Sitzung ("cl-<id>") - "Claude öffnen" holt am PC genau deren Fenster nach vorn
void clalert_show(ClAlertKind kind, const String &title, const String &text, const String &sub,
                  const String &key = "");
void clalert_loop();           // im ui_update() aufrufen (Zeitablauf, "wartet" endet)
void clalert_demo(const String &kind);   // serieller Befehl "cldemo wait|done|err"
