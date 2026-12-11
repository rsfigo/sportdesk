#pragma once
// Zusaetzliche FontAwesome-Icons (nur in den eigenen Schriften enthalten).
// Standard-Symbole wie LV_SYMBOL_WIFI / LV_SYMBOL_SETTINGS gibt es immer.

#include "fonts.h"

#if HAS_CUSTOM_FONTS
  #define ICON_FOOTBALL "\xEF\x87\xA3"   // U+F1E3
  #define ICON_MOTO     "\xEF\x88\x9C"   // U+F21C
  #define ICON_TROPHY   "\xEF\x82\x91"   // U+F091
  #define ICON_PIN      "\xEF\x82\x8D"   // U+F08D
  #define ICON_FLAG     "\xEF\x84\x9E"   // U+F11E
  #define ICON_CLOCK    "\xEF\x80\x97"   // U+F017
  #define ICON_CALENDAR "\xEF\x81\xB3"   // U+F073
  #define ICON_STAR     "\xEF\x80\x85"   // U+F005
  #define ICON_NEWS     "\xEF\x87\xAA"   // U+F1EA
  #define ICON_MOON     "\xEF\x86\x86"   // U+F186
  #define ICON_PLAY     "\xEF\x81\x8B"   // U+F04B
  #define ICON_PAUSE    "\xEF\x81\x8C"   // U+F04C
  #define ICON_PREV     "\xEF\x81\x88"   // U+F048
  #define ICON_NEXT     "\xEF\x81\x91"   // U+F051
  #define ICON_MUSIC    "\xEF\x80\x81"   // U+F001
  #define ICON_PC       "\xEF\x84\x88"   // U+F108
  #define ICON_ROBOT    "\xEF\x95\x84"   // U+F544
  #define ICON_DISCORD  "\xEF\x8E\x92"   // U+F392
  #define ICON_CPU      "\xEF\x8B\x9B"   // U+F2DB
  #define ICON_RAM      "\xEF\x94\xB8"   // U+F538
  #define ICON_DISK     "\xEF\x82\xA0"   // U+F0A0
  #define ICON_NET      "\xEF\x9B\xBF"   // U+F6FF
  #define ICON_GLOBE    "\xEF\x82\xAC"   // U+F0AC
  #define ICON_WINDOW   "\xEF\x8B\x90"   // U+F2D0
  #define ICON_HEART    "\xEF\x80\x84"   // U+F004
  #define ICON_COMMENT  "\xEF\x81\xB5"   // U+F075
  #define ICON_UP       "\xEF\x81\xA2"   // U+F062
  #define ICON_DOWN     "\xEF\x81\xA3"   // U+F063
  #define ICON_TEMP     "\xEF\x8B\x89"   // U+F2C9
  #define ICON_WAIT     "\xEF\x89\x94"   // U+F254
  #define ICON_USER     "\xEF\x80\x87"   // U+F007
  #define ICON_KEYBOARD "\xEF\x84\x9C"   // U+F11C
#else
  #define ICON_FOOTBALL ""
  #define ICON_MOTO     ""
  #define ICON_TROPHY   ""
  #define ICON_PIN      "*"
  #define ICON_FLAG     ""
  #define ICON_CLOCK    ""
  #define ICON_CALENDAR ""
  #define ICON_STAR     "*"
  #define ICON_NEWS     ""
  #define ICON_MOON     ""
#endif
