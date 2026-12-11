#include "lay_theme.h"
#include <ArduinoJson.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl_private.h"

LayTheme g_theme = [] {
  LayTheme t;
  lay_theme_defaults(t);
  return t;
}();

void lay_theme_defaults(LayTheme &t) {
  t.bg = lv_color_hex(0x0F121C);
  t.panel = lv_color_hex(0x1E2436);
  t.panel2 = lv_color_hex(0x2A3148);
  t.panel3 = lv_color_hex(0x343D5A);
  t.text = lv_color_hex(0xF0F0F5);
  t.dim = lv_color_hex(0x8C96AA);
  t.accent = lv_color_hex(0x3A8DFF);
  t.live = lv_color_hex(0x4BE08A);
  t.warn = lv_color_hex(0xE0A030);
  t.err = lv_color_hex(0xE04050);
  t.pin = lv_color_hex(0xFFD23C);
  t.fb = lv_color_hex(0x2ECC71);
  t.gp = lv_color_hex(0xE10600);
  t.pc = lv_color_hex(0x3A8DFF);
  t.claude = lv_color_hex(0xD97757);
  t.discord = lv_color_hex(0x5865F2);
  t.keys = lv_color_hex(0x9B6BFF);
  t.radius = 12;
  t.font = "Montserrat";
  t.reduceMotion = false;
}

struct Tok { const char *name; lv_color_t LayTheme::*field; };
static const Tok TOKENS[] = {
    {"bg", &LayTheme::bg},         {"panel", &LayTheme::panel},   {"panel2", &LayTheme::panel2},
    {"panel3", &LayTheme::panel3}, {"text", &LayTheme::text},     {"dim", &LayTheme::dim},
    {"accent", &LayTheme::accent}, {"live", &LayTheme::live},     {"warn", &LayTheme::warn},
    {"err", &LayTheme::err},       {"pin", &LayTheme::pin},       {"fb", &LayTheme::fb},
    {"gp", &LayTheme::gp},         {"pc", &LayTheme::pc},         {"claude", &LayTheme::claude},
    {"discord", &LayTheme::discord}, {"keys", &LayTheme::keys},
};

static bool parseHex(const char *s, lv_color_t &out) {
  if (*s != '#') return false;
  size_t n = strlen(s + 1);
  for (size_t i = 1; i <= n; i++) if (!isxdigit((unsigned char)s[i])) return false;
  uint32_t v = strtoul(s + 1, nullptr, 16);
  if (n == 3) {
    v = ((v & 0xF00) << 12) | ((v & 0xF00) << 8) | ((v & 0x0F0) << 8) | ((v & 0x0F0) << 4) | ((v & 0x00F) << 4) | (v & 0x00F);
  } else if (n != 6) {
    return false;
  }
  out = lv_color_hex(v);
  return true;
}

bool lay_color(const char *s, lv_color_t &out) {
  if (!s || !*s) return false;
  if (*s == '@') {
    for (auto &t : TOKENS) if (!strcmp(t.name, s + 1)) { out = g_theme.*(t.field); return true; }
    return false;
  }
  return parseHex(s, out);
}

bool lay_theme_from_json(const char *json, size_t len, LayTheme &out) {
  JsonDocument doc;
  if (deserializeJson(doc, json, len)) return false;
  JsonObjectConst o = doc.as<JsonObjectConst>();
  if (o.isNull()) return false;
  lay_theme_defaults(out);
  JsonObjectConst c = o["colors"];
  for (auto &t : TOKENS) {
    const char *v = c[t.name] | "";
    lv_color_t col;
    if (parseHex(v, col)) out.*(t.field) = col;
  }
  out.radius = o["radius"] | 12;
  if (out.radius < 0) out.radius = 0;
  if (out.radius > 60) out.radius = 60;
  out.font = (const char *)(o["font"] | "Montserrat");
  out.reduceMotion = o["reduceMotion"] | false;
  return true;
}

// ---------- vorhandene Objekte umfaerben ----------
static const lv_style_prop_t COLOR_PROPS[] = {
    LV_STYLE_BG_COLOR,     LV_STYLE_BG_GRAD_COLOR, LV_STYLE_TEXT_COLOR, LV_STYLE_BORDER_COLOR,
    LV_STYLE_OUTLINE_COLOR, LV_STYLE_SHADOW_COLOR,  LV_STYLE_LINE_COLOR, LV_STYLE_ARC_COLOR,
    LV_STYLE_IMAGE_RECOLOR,
};

struct Pair { lv_color_t from, to; };

static void recolorObj(lv_obj_t *o, const Pair *pairs, int np) {
  for (uint32_t i = 0; i < o->style_cnt; i++) {
    lv_obj_style_t &os = o->styles[i];
    if (!os.is_local) continue;
    lv_style_t *st = (lv_style_t *)os.style;
    for (lv_style_prop_t p : COLOR_PROPS) {
      lv_style_value_t v;
      if (lv_style_get_prop(st, p, &v) != LV_STYLE_RES_FOUND) continue;
      for (int k = 0; k < np; k++) {
        if (lv_color_eq(v.color, pairs[k].from)) {
          v.color = pairs[k].to;
          lv_style_set_prop(st, p, v);
          break;
        }
      }
    }
  }
  lv_obj_refresh_style(o, LV_PART_ANY, LV_STYLE_PROP_ANY);
  uint32_t n = lv_obj_get_child_count(o);
  for (uint32_t i = 0; i < n; i++) recolorObj(lv_obj_get_child(o, i), pairs, np);
}

void lay_theme_apply(const LayTheme &nt) {
  Pair pairs[sizeof(TOKENS) / sizeof(TOKENS[0])];
  int np = 0;
  for (auto &t : TOKENS) {
    lv_color_t a = g_theme.*(t.field), b = nt.*(t.field);
    if (lv_color_eq(a, b)) continue;
    bool dup = false;   // gleiche alte Farbe fuer zwei Namen: erster gewinnt
    for (int k = 0; k < np; k++) if (lv_color_eq(pairs[k].from, a)) dup = true;
    if (!dup) pairs[np++] = {a, b};
  }
  g_theme = nt;
  if (!np) return;
  lv_display_t *d = lv_display_get_default();
  if (!d) return;
  uint32_t ns = d->screen_cnt;
  for (uint32_t i = 0; i < ns; i++) recolorObj(d->screens[i], pairs, np);
  recolorObj(lv_display_get_layer_top(d), pairs, np);
  recolorObj(lv_display_get_layer_sys(d), pairs, np);
}
