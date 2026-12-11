// LVGL-Konfiguration (nur Abweichungen vom Standard, Rest kommt aus lv_conf_internal.h)
#ifndef LV_CONF_H
#define LV_CONF_H

#define LV_COLOR_DEPTH 16

// LVGL-Speicher: 2 MB Pool im PSRAM (Spiellisten haben viele Objekte, interner RAM bleibt fuer WLAN frei)
#define LV_USE_STDLIB_MALLOC  LV_STDLIB_BUILTIN
#define LV_MEM_SIZE           (2 * 1024 * 1024U)
#define LV_MEM_POOL_INCLUDE   <esp_heap_caps.h>
#define LV_MEM_POOL_ALLOC(size) heap_caps_malloc(size, MALLOC_CAP_SPIRAM)
#define LV_USE_STDLIB_STRING  LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB

#define LV_USE_OS LV_OS_NONE
#define LV_DEF_REFR_PERIOD 20
#define LV_DPI_DEF 130

#define LV_USE_LOG 0
#define LV_USE_ASSERT_NULL 1
#define LV_USE_ASSERT_MALLOC 1

// Schriften: nur die eigenen (src/fonts/), die eingebauten Montserrat-Schriften sind abgeschaltet (spart Flash)
#define LV_FONT_MONTSERRAT_14 0
#define LV_FONT_CUSTOM_DECLARE LV_FONT_DECLARE(font_14)
#define LV_FONT_DEFAULT &font_14

#define LV_USE_QRCODE 1

// Editor-Seiten: TTF-Schriften zur Laufzeit (beliebige Groesse), Screenshots, Verlaufsgrafiken
#define LV_USE_TINY_TTF 1
#define LV_TINY_TTF_FILE_SUPPORT 0
#define LV_TINY_TTF_CACHE_GLYPH_CNT 128
#define LV_USE_SNAPSHOT 1
#define LV_USE_CHART 1
#define LV_USE_ARC 1
#define LV_USE_BAR 1
#define LV_DRAW_SW_COMPLEX 1

#endif
