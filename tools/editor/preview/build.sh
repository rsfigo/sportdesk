#!/bin/sh
# Editor-Vorschau neu bauen (nur noetig, wenn sich src/lay/* oder die Schriften geaendert haben).
# Braucht Emscripten (Mac: brew install emscripten). Ergebnis: tools/editor/preview.js + preview.wasm
# (beide liegen im Repo - Windows braucht zum Benutzen keinen Compiler).
set -e
cd "$(dirname "$0")"
ROOT=../../..
LVGL="${LVGL_DIR:-$HOME/.platformio/sportdesk/libdeps/jc4827w543/lvgl}"
AJSON="${AJSON_DIR:-$HOME/.platformio/sportdesk/libdeps/jc4827w543/ArduinoJson/src}"
if [ ! -d "$LVGL" ]; then echo "LVGL fehlt: erst einmal 'pio run' im Projekt ausfuehren"; exit 1; fi
OUT=build; mkdir -p "$OUT"
CFLAGS="-O2 -ffile-prefix-map=$HOME=~ -DLV_CONF_INCLUDE_SIMPLE -DLV_LVGL_H_INCLUDE_SIMPLE -I. -I$LVGL -I$LVGL/include -I$LVGL/src -I$ROOT/include"
# LVGL einmal als Bibliothek (dauert beim ersten Mal etwas)
if [ ! -f "$OUT/liblvgl.a" ] || [ lv_conf.h -nt "$OUT/liblvgl.a" ]; then
  echo "LVGL uebersetzen ..."
  rm -f "$OUT"/lv_*.o
  export CFLAGS LVGL OUT
  find "$LVGL/src" -name '*.c' | xargs -P 8 -I{} sh -c \
    'f="{}"; o="$OUT/lv_$(echo "$f" | sed "s|$LVGL/src/||; s|/|_|g; s|\.c$|.o|")"; emcc $CFLAGS -c "$f" -o "$o"' 
  emar rcs "$OUT/liblvgl.a" "$OUT"/lv_*.o
fi
echo "Vorschau uebersetzen ..."
# Schriften als C uebersetzen (em++ wuerde .c als C++ behandeln: "const" waere dann nicht exportiert)
for f in font_14 font_18 font_24; do emcc $CFLAGS -c $ROOT/src/fonts/$f.c -o "$OUT/$f.o"; done
em++ $CFLAGS -std=c++17 -I"$AJSON" -DARDUINOJSON_ENABLE_ARDUINO_STRING=0 \
  preview.cpp $ROOT/src/lay/lay_engine.cpp $ROOT/src/lay/lay_data.cpp $ROOT/src/lay/lay_theme.cpp \
  $ROOT/src/lay/lay_catalog.cpp "$OUT/font_14.o" "$OUT/font_18.o" "$OUT/font_24.o" \
  "$OUT/liblvgl.a" \
  -s MODULARIZE=1 -s EXPORT_NAME=SportDeskPreview -s ENVIRONMENT=web -s ALLOW_MEMORY_GROWTH=1 \
  -s INITIAL_MEMORY=33554432 -s EXPORTED_RUNTIME_METHODS='["ccall","cwrap","UTF8ToString","stringToNewUTF8","HEAPU8"]' \
  -s EXPORTED_FUNCTIONS='["_malloc","_free"]' \
  -o ../preview.js
ls -la ../preview.js ../preview.wasm
