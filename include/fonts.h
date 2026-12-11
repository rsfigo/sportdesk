#pragma once
// Schriften: Montserrat mit Umlauten/Akzenten + FontAwesome-Icons (src/fonts/, erzeugt mit tools/make_fonts.py)

#include <Arduino.h>
#include <lvgl.h>

#define HAS_CUSTOM_FONTS 1
LV_FONT_DECLARE(font_14)
LV_FONT_DECLARE(font_18)
LV_FONT_DECLARE(font_24)
LV_FONT_DECLARE(font_num_34)   // nur Ziffern und : + - . /
#define F14 (&font_14)
#define F18 (&font_18)
#define F24 (&font_24)
#define FNUM (&font_num_34)
LV_FONT_DECLARE(font_clock_96)   // nur Ziffern und :
#define FCLOCK (&font_clock_96)

// Text fuer die Anzeige (mit den eigenen Schriften unveraendert)
String tr(const char *utf8);
inline String tr(const String &s) { return tr(s.c_str()); }
