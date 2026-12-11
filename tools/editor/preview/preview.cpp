// Editor-Vorschau: dieselbe Layout-Engine wie auf dem Display (src/lay), mit Emscripten nach WebAssembly gebaut.
// Zeichnet in einen 480x272-Puffer (RGB565 wie am Display), den die Webseite in ein Canvas kopiert.
// Bauen: tools/editor/preview/build.sh
#include <emscripten/emscripten.h>
#include <lvgl.h>
#include <ArduinoJson.h>
#include <map>
#include <string>
#include <time.h>
#include <vector>
#include "../../../src/lay/lay_data.h"
#include "../../../src/lay/lay_engine.h"
#include "../../../src/lay/lay_theme.h"

extern "C" {   // Schriften sind C-Dateien (src/fonts)
LV_FONT_DECLARE(font_14)
LV_FONT_DECLARE(font_18)
LV_FONT_DECLARE(font_24)
}

static const int W = 480, H = 272, TOP_H = 36, NAV_H = 40;
static uint16_t fb565[W * H];
static uint8_t rgba[W * H * 4];
static bool dirty = true;
static double nowMs = 0;
static int64_t clockOverride = 0;   // Zeit des Displays (aus dem Daten-Abzug), sonst Browser-Uhr

static lv_obj_t *scr, *top, *nav, *content, *fullArea, *title, *clockLbl;
static std::string chromeTabs;

static std::map<std::string, std::vector<uint8_t>> fontsData;
struct Img { lv_image_dsc_t dsc; std::vector<uint8_t> px; };
static std::map<uint32_t, Img *> imgs;
static std::string lastErr, catalog, geom;

static uint32_t tickCb() { return (uint32_t)nowMs; }

static void flushCb(lv_display_t *d, const lv_area_t *a, uint8_t *px) {
  int w = a->x2 - a->x1 + 1;
  const uint16_t *src = (const uint16_t *)px;
  for (int y = a->y1; y <= a->y2; y++) {
    for (int x = 0; x < w; x++) {
      uint16_t c = src[(y - a->y1) * w + x];
      fb565[y * W + a->x1 + x] = c;
      uint8_t *o = &rgba[(y * W + a->x1 + x) * 4];
      // RGB565 -> RGB888 wie das Panel (Bits nach oben auffuellen)
      uint8_t r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
      o[0] = (r << 3) | (r >> 2);
      o[1] = (g << 2) | (g >> 4);
      o[2] = (b << 3) | (b >> 2);
      o[3] = 255;
    }
  }
  dirty = true;
  lv_display_flush_ready(d);
}

static bool fontData(const char *name, const void **data, size_t *len) {
  auto it = fontsData.find(name);
  if (it == fontsData.end() || it->second.empty()) return false;
  *data = it->second.data();
  *len = it->second.size();
  return true;
}

static const void *image(uint32_t id) {
  auto it = imgs.find(id);
  return it == imgs.end() ? nullptr : &it->second->dsc;
}

static void action(const char *, const char *) {}   // in der Vorschau keine Aktionen am PC ausloesen

static int64_t nowS() { return clockOverride ? clockOverride + (int64_t)(nowMs / 1000) : (int64_t)time(nullptr); }

static lv_obj_t *bar(int y, int h) {
  lv_obj_t *b = lv_obj_create(scr);
  lv_obj_set_pos(b, 0, y);
  lv_obj_set_size(b, W, h);
  lv_obj_set_style_bg_color(b, g_theme.panel, 0);
  lv_obj_set_style_border_width(b, 0, 0);
  lv_obj_set_style_radius(b, 0, 0);
  lv_obj_set_style_pad_all(b, 0, 0);
  lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
  return b;
}

static void buildChrome() {
  // Kopf- und Tab-Leiste wie am Display (ui.cpp): gleiche Hoehen, Farben und Schriften
  top = bar(0, TOP_H);
  title = lv_label_create(top);
  lv_obj_set_style_text_font(title, &font_18, 0);
  lv_obj_set_style_text_color(title, g_theme.accent, 0);
  lv_label_set_text(title, LV_SYMBOL_HOME " Start");
  lv_obj_align(title, LV_ALIGN_LEFT_MID, 12, 0);
  clockLbl = lv_label_create(top);
  lv_obj_set_style_text_font(clockLbl, &font_18, 0);
  lv_obj_set_style_text_color(clockLbl, g_theme.text, 0);
  lv_label_set_text(clockLbl, "--:--");
  lv_obj_align(clockLbl, LV_ALIGN_RIGHT_MID, -82, 0);
  lv_obj_t *wifi = lv_label_create(top);
  lv_obj_set_style_text_font(wifi, &font_18, 0);
  lv_obj_set_style_text_color(wifi, g_theme.text, 0);
  lv_label_set_text(wifi, LV_SYMBOL_WIFI);
  lv_obj_align(wifi, LV_ALIGN_RIGHT_MID, -48, 0);
  lv_obj_t *gear = lv_label_create(top);
  lv_obj_set_style_text_font(gear, &font_18, 0);
  lv_obj_set_style_text_color(gear, g_theme.text, 0);
  lv_label_set_text(gear, LV_SYMBOL_SETTINGS);
  lv_obj_align(gear, LV_ALIGN_RIGHT_MID, -12, 0);
  nav = bar(H - NAV_H, NAV_H);
  content = lv_obj_create(scr);
  lv_obj_set_pos(content, 0, TOP_H);
  lv_obj_set_size(content, W, H - TOP_H - NAV_H);
  lv_obj_set_style_bg_opa(content, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(content, 0, 0);
  lv_obj_set_style_radius(content, 0, 0);
  lv_obj_set_style_pad_all(content, 0, 0);
  lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
  fullArea = lv_obj_create(scr);
  lv_obj_set_pos(fullArea, 0, 0);
  lv_obj_set_size(fullArea, W, H);
  lv_obj_set_style_bg_color(fullArea, g_theme.bg, 0);
  lv_obj_set_style_bg_opa(fullArea, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(fullArea, 0, 0);
  lv_obj_set_style_radius(fullArea, 0, 0);
  lv_obj_set_style_pad_all(fullArea, 0, 0);
  lv_obj_remove_flag(fullArea, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(fullArea, LV_OBJ_FLAG_HIDDEN);
}

static void buildNav(const std::vector<std::string> &tabs) {
  lv_obj_clean(nav);
  static const struct { const char *key, *icon, *name; uint32_t col; } T[] = {
      {"home", LV_SYMBOL_HOME, "Start", 0}, {"football", "\xEF\x87\xA3", "Fußball", 1}, {"motogp", "\xEF\x88\x9C", "MotoGP", 2},
      {"pc", "\xEF\x84\x88", "PC", 3}, {"claude", "\xEF\x95\x84", "Claude", 4}, {"keys", "\xEF\x84\x9C", "Shortcuts", 5}};
  int n = tabs.size();
  if (!n) return;
  int w = (W - 6 - n * 6) / n, x = 6;
  bool iconsOnly = n >= 5;
  for (auto &k : tabs) {
    for (auto &t : T) {
      if (k != t.key) continue;
      lv_obj_t *b = lv_obj_create(nav);
      lv_obj_set_size(b, w, NAV_H - 8);
      lv_obj_set_pos(b, x, 4);
      lv_obj_set_style_radius(b, 8, 0);
      lv_obj_set_style_border_width(b, 0, 0);
      lv_obj_set_style_bg_color(b, k == "home" ? g_theme.accent : g_theme.panel2, 0);
      lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_t *l = lv_label_create(b);
      lv_obj_set_style_text_font(l, &font_14, 0);
      lv_obj_set_style_text_color(l, g_theme.text, 0);
      std::string s = iconsOnly ? std::string(t.icon) : std::string(t.icon) + " " + t.name;
      lv_label_set_text(l, s.c_str());
      lv_obj_center(l);
      x += w + 6;
    }
  }
}

extern "C" {

EMSCRIPTEN_KEEPALIVE void pv_init() {
  lv_init();
  lv_tick_set_cb(tickCb);
  lv_display_t *d = lv_display_create(W, H);
  static uint16_t buf[W * 40];
  lv_display_set_buffers(d, buf, nullptr, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
  lv_display_set_flush_cb(d, flushCb);
  lv_theme_t *th = lv_theme_default_init(d, lv_palette_main(LV_PALETTE_BLUE), lv_palette_main(LV_PALETTE_RED), true, &font_14);
  lv_display_set_theme(d, th);
  scr = lv_screen_active();
  lv_obj_set_style_bg_color(scr, g_theme.bg, 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  buildChrome();
  buildNav({"home", "football", "pc", "claude", "keys"});
  LayHost h;
  h.font_data = fontData;
  h.image = image;
  h.action = action;
  h.now = nowS;
  h.builtin14 = &font_14;
  h.builtin18 = &font_18;
  h.builtin24 = &font_24;
  lay_init(h);
  lay_set_editing(true);
}

// Tabs der Tab-Leiste als Liste mit Kommas ("home,football,pc")
EMSCRIPTEN_KEEPALIVE void pv_tabs(const char *csv) {
  std::vector<std::string> tabs;
  std::string s = csv, cur;
  for (char c : s + ",") {
    if (c == ',') { if (!cur.empty()) tabs.push_back(cur); cur.clear(); }
    else cur += c;
  }
  buildNav(tabs);
}

EMSCRIPTEN_KEEPALIVE void pv_font(const char *name, const uint8_t *data, int len) {
  lay_clear();
  lay_fonts_flush();
  fontsData[name].assign(data, data + len);
}

EMSCRIPTEN_KEEPALIVE void pv_image(uint32_t id, int w, int h, const uint8_t *px) {
  Img *im = imgs[id];
  if (!im) { im = new Img(); imgs[id] = im; }
  im->px.assign(px, px + w * h * 2);
  memset(&im->dsc, 0, sizeof im->dsc);
  im->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
  im->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
  im->dsc.header.w = w;
  im->dsc.header.h = h;
  im->dsc.header.stride = w * 2;
  im->dsc.data_size = im->px.size();
  im->dsc.data = im->px.data();
}

// Layout laden; Rueckgabe: "" oder Fehlermeldung
EMSCRIPTEN_KEEPALIVE const char *pv_load(const char *json, int len) {
  std::string err;
  bool full = std::string(json, len).find("\"area\":\"full\"") != std::string::npos;
  static bool wasFull = false;
  if (full != wasFull) lay_clear();
  if (!lay_load(full ? fullArea : content, json, len, &err)) {
    lastErr = err.empty() ? "Fehler" : err;
    return lastErr.c_str();
  }
  wasFull = full;
  if (full) lv_obj_remove_flag(fullArea, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(fullArea, LV_OBJ_FLAG_HIDDEN);
  lv_obj_set_style_bg_color(scr, g_theme.bg, 0);
  lastErr = err;   // Hinweise (z.B. ausgelassene Widgets)
  return lastErr.c_str();
}

EMSCRIPTEN_KEEPALIVE void pv_editing(int on) { lay_set_editing(on != 0); }

// Werte wie vom Display ({"now":..,"v":{key:[typ,num,num2,text,text2,img,[verlauf]]}})
EMSCRIPTEN_KEEPALIVE void pv_data(const char *json) {
  JsonDocument d;
  if (deserializeJson(d, json)) return;
  long long dn = d["now"] | 0LL;
  if (dn > 1700000000) clockOverride = dn - (int64_t)(nowMs / 1000);
  JsonObjectConst v = d["v"];
  // was nicht mehr geliefert wird, ist weg (z.B. PC getrennt)
  static std::vector<std::string> known;
  for (auto &k : known) if (v[k.c_str()].isNull()) lay_unset(k.c_str());
  known.clear();
  for (JsonPairConst p : v) {
    const char *k = p.key().c_str();
    JsonArrayConst a = p.value();
    int type = a[0] | 0;
    double num = a[1] | 0.0, num2 = a[2] | 0.0;
    std::string t = a[3] | "", t2 = a[4] | "";
    uint32_t img = a[5] | 0u;
    known.push_back(k);
    switch (type) {
      case LT_NUM: lay_set_num(k, num, t, t2, num2); break;
      case LT_PCT: lay_set_pct(k, num, t2, num2); break;
      case LT_TEXT: lay_set_text(k, t, t2); break;
      case LT_BOOL: lay_set_bool(k, num != 0, t); break;
      case LT_IMAGE: lay_set_image(k, img, t, t2); break;
      case LT_SERIES: {
        std::vector<float> s;
        for (JsonVariantConst f : a[6].as<JsonArrayConst>()) s.push_back(f.as<float>());
        lay_set_series(k, s.data(), s.size(), t);
        break;
      }
    }
  }
}

// Zeit weiterzaehlen und zeichnen. Rueckgabe 1 = Bild hat sich geaendert
EMSCRIPTEN_KEEPALIVE int pv_tick(double ms) {
  nowMs = ms;
  int64_t n = nowS();
  static int64_t lastMin = -1;
  if (n / 60 != lastMin) {
    lastMin = n / 60;
    time_t t = (time_t)n;
    struct tm tm;
    localtime_r(&t, &tm);
    char b[8];
    snprintf(b, sizeof b, "%02d:%02d", tm.tm_hour, tm.tm_min);
    lv_label_set_text(clockLbl, b);
  }
  lay_tick();
  lv_timer_handler();
  int r = dirty;
  dirty = false;
  return r;
}

EMSCRIPTEN_KEEPALIVE uint8_t *pv_fb() { return rgba; }
EMSCRIPTEN_KEEPALIVE const char *pv_catalog() { return lay_catalog_json(); }
EMSCRIPTEN_KEEPALIVE const char *pv_geometry() { geom = lay_geometry_json(); return geom.c_str(); }
EMSCRIPTEN_KEEPALIVE void pv_title(const char *t) { lv_label_set_text(title, t); }
}
