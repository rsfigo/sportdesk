// Layout-Engine (siehe lay_engine.h). Baut LVGL-Objekte aus JSON, bindet sie an lay_data und animiert sie.
#include "lay_engine.h"
#include <ArduinoJson.h>
#include <math.h>
#include <string.h>
#include <time.h>
#include <algorithm>
#include <map>
#include <set>
#include <vector>
#include "lay_catalog.h"
#include "lay_data.h"
#include "lay_theme.h"

static LayHost H;

// ---------- Schriften ----------
struct FontKey { std::string name; int size; bool operator<(const FontKey &o) const { return name < o.name || (name == o.name && size < o.size); } };
static std::map<FontKey, lv_font_t *> fonts;   // TTF-Instanzen
static const int FA_SIZE_MIN = 10;

static const lv_font_t *builtinFor(int size) {
  if (size <= 15) return H.builtin14;
  if (size <= 20) return H.builtin18;
  return H.builtin24;
}

static lv_font_t *ttf(const std::string &name, int size) {
  FontKey k{name, size};
  auto it = fonts.find(k);
  if (it != fonts.end()) return it->second;
  const void *d = nullptr;
  size_t n = 0;
  lv_font_t *f = nullptr;
  if (H.font_data && H.font_data(name.c_str(), &d, &n) && d && n) {
    f = lv_tiny_ttf_create_data_ex(d, n, size, LV_FONT_KERNING_NORMAL, 96);
  }
  fonts[k] = f;   // auch "nicht vorhanden" merken
  return f;
}

// Familie + Staerke + Groesse -> Schrift; Symbole (FontAwesome) als Rueckfall-Schrift
static const lv_font_t *fontFor(const std::string &famIn, const std::string &weight, int size) {
  if (size < 8) size = 8;
  if (size > 160) size = 160;
  std::string fam = famIn.empty() ? g_theme.font : famIn;
  if (fam == "System") return builtinFor(size);
  static const char *ORDER[] = {"", "Medium", "Regular", "Bold"};
  lv_font_t *f = nullptr;
  for (const char *w : ORDER) {
    std::string wt = *w ? w : weight;
    if (wt.empty()) continue;
    f = ttf(fam + "-" + wt, size);
    if (f) break;
  }
  if (!f) {   // Familie fehlt am Geraet -> Montserrat, dann eingebaute Bitmap-Schrift
    f = ttf(std::string("Montserrat-") + (weight == "Bold" ? "Bold" : "Medium"), size);
    if (!f) return builtinFor(size);
  }
  if (!f->fallback) {
    lv_font_t *fa = ttf("FontAwesome", size < FA_SIZE_MIN ? FA_SIZE_MIN : size);
    f->fallback = fa ? fa : builtinFor(size);
  }
  return f;
}

void lay_fonts_flush() {
  for (auto &kv : fonts) if (kv.second) lv_tiny_ttf_destroy(kv.second);
  fonts.clear();
}

// ---------- Widgets ----------
struct WStyle {
  std::string font, weight = "Bold", weight2 = "Medium";
  int size = 0, size2 = 0;
  lv_color_t color, color2, accent, track;
  int align = 1;   // 0 links, 1 Mitte, 2 rechts
  int ls = 0, lh = 0;
  int textCase = 0;   // 1 GROSS, 2 klein
  bool tshadow = false;
  lv_color_t tsColor;
};

struct WAnim {
  std::string enter = "none", ease = "out", loop = "none", number = "smooth", change = "none", exit = "none";
  int ms = 400, delay = 0, loopMs = 1200, numMs = 700, intensity = 100;
};

struct W {
  std::string id, type, view, key, in;
  const LayDef *def = nullptr;
  lv_obj_t *box = nullptr;
  lv_obj_t *val = nullptr, *valSh = nullptr, *cap = nullptr, *sub = nullptr;   // Labels
  lv_obj_t *bar = nullptr, *arc = nullptr, *chart = nullptr, *img = nullptr, *dot = nullptr;
  lv_chart_series_t *ser = nullptr;
  lv_obj_t *btn[3] = {nullptr, nullptr, nullptr};
  WStyle st;
  WAnim an;
  std::string caption, text, icon, shortcut;
  int index = 0, count = 3, decimals = 0;
  uint32_t seenVer = 0;
  bool seenValid = false;
  // Zahl-Animation
  double shown = NAN, from = 0, to = 0;
  std::vector<float> hist;   // eigener Verlauf fuer "graph" bei Prozentwerten
  std::string lastText;
};
static std::vector<W *> ws;
static lv_obj_t *root = nullptr;
static std::string area = "content";
static int64_t lastSecond = -1;
static bool editing = false;
void lay_set_editing(bool e) { editing = e; }

static lv_anim_path_cb_t easing(const std::string &e) {
  if (e == "linear") return lv_anim_path_linear;
  if (e == "in") return lv_anim_path_ease_in;
  if (e == "inout") return lv_anim_path_ease_in_out;
  if (e == "overshoot") return lv_anim_path_overshoot;
  if (e == "bounce") return lv_anim_path_bounce;
  return lv_anim_path_ease_out;
}

static lv_obj_t *mkLabel(lv_obj_t *p, const lv_font_t *f, lv_color_t c) {
  lv_obj_t *l = lv_label_create(p);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, c, 0);
  lv_label_set_text(l, "");
  return l;
}

static void plain(lv_obj_t *o) {
  lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(o, 0, 0);
  lv_obj_set_style_pad_all(o, 0, 0);
  lv_obj_set_style_radius(o, 0, 0);
  lv_obj_set_style_shadow_width(o, 0, 0);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
}

static lv_text_align_t textAlign(const W &w) {
  return w.st.align == 0 ? LV_TEXT_ALIGN_LEFT : w.st.align == 2 ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_CENTER;
}

static std::string applyCase(const W &w, const std::string &s) {
  if (!w.st.textCase) return s;
  std::string o = s;
  for (auto &c : o) {
    if ((unsigned char)c >= 0x80) continue;   // Umlaute bleiben (UTF-8)
    c = w.st.textCase == 1 ? toupper((unsigned char)c) : tolower((unsigned char)c);
  }
  return o;
}

static void setText(W &w, lv_obj_t *l, const std::string &s) {
  if (!l) return;
  std::string t = applyCase(w, s);
  if (strcmp(lv_label_get_text(l), t.c_str())) lv_label_set_text(l, t.c_str());
  if (l == w.val && w.valSh && strcmp(lv_label_get_text(w.valSh), t.c_str())) lv_label_set_text(w.valSh, t.c_str());
}

static const lv_font_t *mainFont(const W &w, int defSize) {
  return fontFor(w.st.font, w.st.weight, w.st.size ? w.st.size : defSize);
}
static const lv_font_t *subFont(const W &w, int mainSize) {
  int s = w.st.size2 ? w.st.size2 : (int)lround(mainSize * 0.45);
  if (s < 12) s = 12;
  return fontFor(w.st.font, w.st.weight2, s);
}

static int defMainSize(const W &w) {
  int h = lv_obj_get_content_height(w.box);
  int s = (int)(h * 0.42);
  if (s > 48) s = 48;
  if (s < 14) s = 14;
  return s;
}

static void styleLabel(W &w, lv_obj_t *l) {
  lv_obj_set_style_text_letter_space(l, w.st.ls, 0);
  lv_obj_set_style_text_line_space(l, w.st.lh, 0);
  lv_obj_set_style_text_align(l, textAlign(w), 0);
}

// Hauptwert (mit optionalem Textschatten = versetzte Kopie dahinter)
static lv_obj_t *mkValue(W &w, lv_obj_t *p, const lv_font_t *f) {
  if (w.st.tshadow) {
    w.valSh = mkLabel(p, f, w.st.tsColor);
    styleLabel(w, w.valSh);
    lv_obj_set_style_opa(w.valSh, LV_OPA_60, 0);
  }
  w.val = mkLabel(p, f, w.st.color);
  styleLabel(w, w.val);
  return w.val;
}

static void placeShadow(W &w) {
  if (!w.valSh || !w.val) return;
  lv_obj_update_layout(w.val);
  lv_obj_set_pos(w.valSh, lv_obj_get_x(w.val) + 2, lv_obj_get_y(w.val) + 2);
  lv_obj_set_size(w.valSh, lv_obj_get_width(w.val), lv_obj_get_height(w.val));
}

// Spalte: [Titel] Wert [Untertext], horizontal nach align, vertikal zentriert
static void columnLayout(W &w) {
  lv_obj_set_flex_flow(w.box, LV_FLEX_FLOW_COLUMN);
  lv_flex_align_t a = w.st.align == 0 ? LV_FLEX_ALIGN_START : w.st.align == 2 ? LV_FLEX_ALIGN_END : LV_FLEX_ALIGN_CENTER;
  lv_obj_set_flex_align(w.box, LV_FLEX_ALIGN_CENTER, a, a);
  lv_obj_set_style_pad_row(w.box, 2, 0);
}

// ----- Aufbau je Darstellung -----
static void buildNumberLike(W &w, bool withCaption) {
  int ms = defMainSize(w);
  columnLayout(w);
  if (withCaption && !w.caption.empty()) {
    w.cap = mkLabel(w.box, subFont(w, ms), w.st.color2);
    styleLabel(w, w.cap);
    setText(w, w.cap, w.caption);
  }
  if (w.st.tshadow) lv_obj_add_flag(w.box, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
  mkValue(w, w.box, mainFont(w, ms));
  if (w.valSh) lv_obj_add_flag(w.valSh, LV_OBJ_FLAG_IGNORE_LAYOUT);
  w.sub = mkLabel(w.box, subFont(w, ms), w.st.color2);
  styleLabel(w, w.sub);
}

static void buildBar(W &w) {
  int ms = w.st.size ? w.st.size : 16;
  lv_obj_set_flex_flow(w.box, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(w.box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_set_style_pad_row(w.box, 4, 0);
  bool tiny = lv_obj_get_content_height(w.box) < 30;
  if (!tiny) {
    lv_obj_t *row = lv_obj_create(w.box);
    plain(row);
    lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
    w.cap = mkLabel(row, subFont(w, ms * 2), w.st.color2);
    lv_obj_align(w.cap, LV_ALIGN_LEFT_MID, 0, 0);
    setText(w, w.cap, w.caption);
    mkValue(w, row, mainFont(w, ms));
    lv_obj_align(w.val, LV_ALIGN_RIGHT_MID, 0, 0);
  }
  w.bar = lv_bar_create(w.box);
  int bh = tiny ? lv_obj_get_content_height(w.box) : 10;
  lv_obj_set_size(w.bar, lv_pct(100), bh < 2 ? 2 : bh);
  lv_bar_set_range(w.bar, 0, 1000);
  lv_obj_set_style_bg_color(w.bar, w.st.track, LV_PART_MAIN);
  lv_obj_set_style_bg_opa(w.bar, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(w.bar, w.st.accent, LV_PART_INDICATOR);
  lv_obj_set_style_radius(w.bar, bh / 2 + 1, LV_PART_MAIN);
  lv_obj_set_style_radius(w.bar, bh / 2 + 1, LV_PART_INDICATOR);
  lv_obj_set_style_anim_duration(w.bar, g_theme.reduceMotion ? 0 : 500, 0);
  if (!tiny) {
    w.sub = mkLabel(w.box, subFont(w, ms * 2), w.st.color2);
  }
}

static void buildRing(W &w) {
  int cw = lv_obj_get_content_width(w.box), ch = lv_obj_get_content_height(w.box);
  int d = cw < ch ? cw : ch;
  w.arc = lv_arc_create(w.box);
  lv_obj_set_size(w.arc, d, d);
  lv_obj_center(w.arc);
  lv_arc_set_bg_angles(w.arc, 135, 45);
  lv_arc_set_range(w.arc, 0, 1000);
  lv_arc_set_value(w.arc, 0);
  lv_obj_remove_style(w.arc, nullptr, LV_PART_KNOB);
  lv_obj_remove_flag(w.arc, LV_OBJ_FLAG_CLICKABLE);
  int th = d / 10 < 4 ? 4 : d / 10;
  lv_obj_set_style_arc_width(w.arc, th, LV_PART_MAIN);
  lv_obj_set_style_arc_width(w.arc, th, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(w.arc, w.st.track, LV_PART_MAIN);
  lv_obj_set_style_arc_color(w.arc, w.st.accent, LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(w.arc, true, LV_PART_INDICATOR);
  lv_obj_set_style_pad_all(w.arc, 0, 0);
  lv_obj_t *mid = lv_obj_create(w.arc);
  plain(mid);
  lv_obj_set_size(mid, d - 2 * th - 4, LV_SIZE_CONTENT);
  lv_obj_center(mid);
  lv_obj_set_flex_flow(mid, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(mid, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  int ms = w.st.size ? w.st.size : (d / 4 < 14 ? 14 : d / 4);
  mkValue(w, mid, mainFont(w, ms));
  if (w.valSh) lv_obj_add_flag(w.valSh, LV_OBJ_FLAG_IGNORE_LAYOUT);
  lv_obj_set_style_text_align(w.val, LV_TEXT_ALIGN_CENTER, 0);
  if (!w.caption.empty()) {
    w.cap = mkLabel(mid, subFont(w, ms), w.st.color2);
    lv_obj_set_style_text_align(w.cap, LV_TEXT_ALIGN_CENTER, 0);
    setText(w, w.cap, w.caption);
  }
  w.st.align = 1;
}

static void buildGraph(W &w) {
  int ms = w.st.size ? w.st.size : 16;
  w.chart = lv_chart_create(w.box);
  lv_obj_set_size(w.chart, lv_pct(100), lv_pct(100));
  lv_obj_center(w.chart);
  lv_chart_set_type(w.chart, LV_CHART_TYPE_LINE);
  lv_chart_set_point_count(w.chart, 40);
  lv_chart_set_div_line_count(w.chart, 0, 0);
  lv_chart_set_update_mode(w.chart, LV_CHART_UPDATE_MODE_SHIFT);
  lv_obj_set_style_bg_opa(w.chart, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(w.chart, 0, 0);
  lv_obj_set_style_pad_all(w.chart, 0, 0);
  lv_obj_set_style_size(w.chart, 0, 0, LV_PART_INDICATOR);   // keine Punkte
  lv_obj_set_style_line_width(w.chart, 2, LV_PART_ITEMS);
  w.ser = lv_chart_add_series(w.chart, w.st.accent, LV_CHART_AXIS_PRIMARY_Y);
  lv_chart_set_axis_range(w.chart, LV_CHART_AXIS_PRIMARY_Y, 0, 1000);
  lv_obj_t *ov = lv_obj_create(w.box);
  plain(ov);
  lv_obj_set_size(ov, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_align(ov, LV_ALIGN_TOP_LEFT, 0, 0);
  w.cap = mkLabel(ov, subFont(w, ms * 2), w.st.color2);
  lv_obj_align(w.cap, LV_ALIGN_LEFT_MID, 0, 0);
  setText(w, w.cap, w.caption);
  mkValue(w, ov, mainFont(w, ms));
  lv_obj_align(w.val, LV_ALIGN_RIGHT_MID, 0, 0);
}

static void buildDot(W &w) {
  lv_obj_set_flex_flow(w.box, LV_FLEX_FLOW_ROW);
  lv_flex_align_t a = w.st.align == 0 ? LV_FLEX_ALIGN_START : w.st.align == 2 ? LV_FLEX_ALIGN_END : LV_FLEX_ALIGN_CENTER;
  lv_obj_set_flex_align(w.box, a, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(w.box, 8, 0);
  int ms = w.st.size ? w.st.size : 16;
  w.dot = lv_obj_create(w.box);
  plain(w.dot);
  lv_obj_set_size(w.dot, ms * 0.7, ms * 0.7);
  lv_obj_set_style_radius(w.dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(w.dot, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(w.dot, g_theme.dim, 0);
  w.cap = nullptr;
  mkValue(w, w.box, mainFont(w, ms));
  if (w.valSh) lv_obj_add_flag(w.valSh, LV_OBJ_FLAG_IGNORE_LAYOUT);
}

static void buildText(W &w, bool twoLines) {
  int ms = w.st.size ? w.st.size : 18;
  columnLayout(w);
  if (!w.caption.empty()) {
    w.cap = mkLabel(w.box, subFont(w, ms * 2), w.st.color2);
    styleLabel(w, w.cap);
    setText(w, w.cap, w.caption);
  }
  mkValue(w, w.box, mainFont(w, ms));
  if (w.valSh) lv_obj_add_flag(w.valSh, LV_OBJ_FLAG_IGNORE_LAYOUT);
  lv_obj_set_width(w.val, lv_pct(100));
  lv_label_set_long_mode(w.val, LV_LABEL_LONG_MODE_DOTS);
  if (twoLines) {
    w.sub = mkLabel(w.box, subFont(w, ms * 2), w.st.color2);
    styleLabel(w, w.sub);
    lv_obj_set_width(w.sub, lv_pct(100));
    lv_label_set_long_mode(w.sub, LV_LABEL_LONG_MODE_DOTS);
  }
}

static void actionCb(lv_event_t *e) {
  const char *a = (const char *)lv_event_get_user_data(e);
  if (H.action && a) H.action(a[0] == 'm' ? "media" : "sc", a + 2);
}

static void buildControls(W &w) {
  lv_obj_set_flex_flow(w.box, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(w.box, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  static const char *ACT[3] = {"m:prev", "m:pp", "m:next"};
  static const char *ICO[3] = {LV_SYMBOL_PREV, LV_SYMBOL_PLAY, LV_SYMBOL_NEXT};
  int h = lv_obj_get_content_height(w.box);
  int ms = w.st.size ? w.st.size : (h / 2 < 14 ? 14 : h / 2);
  for (int i = 0; i < 3; i++) {
    lv_obj_t *b = lv_button_create(w.box);
    lv_obj_set_size(b, i == 1 ? h : h * 0.8, i == 1 ? h : h * 0.8);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_bg_color(b, i == 1 ? w.st.accent : w.st.track, 0);
    lv_obj_t *l = mkLabel(b, builtinFor(ms), i == 1 ? lv_color_black() : w.st.color);
    lv_label_set_text(l, ICO[i]);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, actionCb, LV_EVENT_CLICKED, (void *)ACT[i]);
    w.btn[i] = b;
  }
}

static void buildMedia(W &w, bool compact) {
  int ch = lv_obj_get_content_height(w.box);
  w.img = lv_image_create(w.box);
  int cs = compact ? ch : ch;
  lv_obj_set_size(w.img, cs, cs);
  lv_obj_align(w.img, LV_ALIGN_LEFT_MID, 0, 0);
  lv_image_set_inner_align(w.img, LV_IMAGE_ALIGN_COVER);
  lv_obj_set_style_radius(w.img, 8, 0);
  lv_obj_set_style_clip_corner(w.img, true, 0);
  lv_obj_set_style_bg_color(w.img, w.st.track, 0);
  lv_obj_set_style_bg_opa(w.img, LV_OPA_COVER, 0);
  lv_obj_t *col = lv_obj_create(w.box);
  plain(col);
  int x = cs + 10;
  lv_obj_set_size(col, lv_obj_get_content_width(w.box) - x, ch);
  lv_obj_set_pos(col, x, 0);
  lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_set_style_pad_row(col, 3, 0);
  int ms = w.st.size ? w.st.size : 18;
  w.val = mkLabel(col, mainFont(w, ms), w.st.color);
  lv_obj_set_width(w.val, lv_pct(100));
  lv_label_set_long_mode(w.val, LV_LABEL_LONG_MODE_DOTS);
  w.sub = mkLabel(col, subFont(w, ms * 2), w.st.color2);
  lv_obj_set_width(w.sub, lv_pct(100));
  lv_label_set_long_mode(w.sub, LV_LABEL_LONG_MODE_DOTS);
  if (!compact) {
    w.bar = lv_bar_create(col);
    lv_obj_set_size(w.bar, lv_pct(100), 4);
    lv_bar_set_range(w.bar, 0, 1000);
    lv_obj_set_style_bg_color(w.bar, w.st.track, LV_PART_MAIN);
    lv_obj_set_style_bg_color(w.bar, w.st.accent, LV_PART_INDICATOR);
  }
}

static void buildCover(W &w) {
  w.img = lv_image_create(w.box);
  lv_obj_set_size(w.img, lv_pct(100), lv_pct(100));
  lv_obj_center(w.img);
  lv_image_set_inner_align(w.img, LV_IMAGE_ALIGN_COVER);
  lv_obj_set_style_clip_corner(w.box, true, 0);
}

static void buildMatch(W &w, bool compact) {
  int ms = w.st.size ? w.st.size : (compact ? 16 : 22);
  lv_obj_t *row = lv_obj_create(w.box);
  plain(row);
  lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_align(row, compact ? LV_ALIGN_CENTER : LV_ALIGN_TOP_MID, 0, compact ? 0 : 4);
  const lv_font_t *f2 = fontFor(w.st.font, w.st.weight2, compact ? ms : (int)(ms * 0.7));
  w.cap = mkLabel(row, f2, w.st.color);   // Heim
  lv_obj_set_width(w.cap, lv_pct(38));
  lv_label_set_long_mode(w.cap, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_style_text_align(w.cap, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_align(w.cap, LV_ALIGN_LEFT_MID, 0, 0);
  w.val = mkLabel(row, mainFont(w, ms), w.st.color);   // Stand
  lv_obj_align(w.val, LV_ALIGN_CENTER, 0, 0);
  w.sub = mkLabel(row, f2, w.st.color);   // Gast
  lv_obj_set_width(w.sub, lv_pct(38));
  lv_label_set_long_mode(w.sub, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_align(w.sub, LV_ALIGN_RIGHT_MID, 0, 0);
  if (!compact) {
    w.dot = mkLabel(w.box, subFont(w, ms * 2), w.st.color2);   // Status / Liga
    lv_obj_align(w.dot, LV_ALIGN_BOTTOM_MID, 0, -2);
  }
}

static void buildGp(W &w, bool countdownOnly) {
  int ms = w.st.size ? w.st.size : (countdownOnly ? 28 : 20);
  columnLayout(w);
  if (!countdownOnly) {
    w.cap = mkLabel(w.box, mainFont(w, ms), w.st.color);
    styleLabel(w, w.cap);
    lv_obj_set_width(w.cap, lv_pct(100));
    lv_label_set_long_mode(w.cap, LV_LABEL_LONG_MODE_DOTS);
  }
  w.val = mkLabel(w.box, countdownOnly ? mainFont(w, ms) : fontFor(w.st.font, w.st.weight, (int)(ms * 0.8)),
                  countdownOnly ? w.st.color : w.st.accent);
  styleLabel(w, w.val);
  w.sub = mkLabel(w.box, subFont(w, ms * 2), w.st.color2);
  styleLabel(w, w.sub);
  lv_obj_set_width(w.sub, lv_pct(100));
  lv_label_set_long_mode(w.sub, LV_LABEL_LONG_MODE_DOTS);
}

static void buildList(W &w) {
  int ms = w.st.size ? w.st.size : 14;
  w.val = mkLabel(w.box, mainFont(w, ms), w.st.color);
  lv_obj_set_width(w.val, lv_pct(100));
  lv_obj_set_style_text_line_space(w.val, w.st.lh ? w.st.lh : 4, 0);
  lv_label_set_long_mode(w.val, LV_LABEL_LONG_MODE_CLIP);
  lv_obj_align(w.val, LV_ALIGN_TOP_LEFT, 0, 0);
}

static std::string utf8(uint32_t cp) {
  std::string s;
  if (cp < 0x80) s += (char)cp;
  else if (cp < 0x800) { s += (char)(0xC0 | (cp >> 6)); s += (char)(0x80 | (cp & 0x3F)); }
  else { s += (char)(0xE0 | (cp >> 12)); s += (char)(0x80 | ((cp >> 6) & 0x3F)); s += (char)(0x80 | (cp & 0x3F)); }
  return s;
}

static void buildButton(W &w, bool iconOnly) {
  lv_obj_add_flag(w.box, LV_OBJ_FLAG_CLICKABLE);
  static std::set<std::string> args;   // Callback-Argumente: Set-Elemente bleiben an ihrer Adresse
  const std::string &arg = *args.insert("s:" + w.shortcut).first;
  lv_obj_add_event_cb(w.box, actionCb, LV_EVENT_CLICKED, (void *)arg.c_str());
  lv_obj_set_style_bg_opa(w.box, LV_OPA_80, LV_STATE_PRESSED);
  lv_obj_set_style_transform_scale(w.box, 245, LV_STATE_PRESSED);
  columnLayout(w);
  int h = lv_obj_get_content_height(w.box);
  int ms = w.st.size ? w.st.size : 14;
  w.dot = mkLabel(w.box, fontFor(w.st.font, w.st.weight, iconOnly ? (h * 0.55 < 14 ? 14 : (int)(h * 0.55)) : (int)(ms * 1.6)),
                  w.st.color);   // Symbol
  if (!iconOnly) {
    w.val = mkLabel(w.box, mainFont(w, ms), w.st.color);
    lv_obj_set_width(w.val, lv_pct(100));
    lv_obj_set_style_text_align(w.val, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(w.val, LV_LABEL_LONG_MODE_DOTS);
  }
}

static void buildClock(W &w) {
  int ms = w.st.size ? w.st.size : defMainSize(w);
  columnLayout(w);
  lv_obj_set_style_pad_row(w.box, 0, 0);
  if (w.st.tshadow) lv_obj_add_flag(w.box, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
  mkValue(w, w.box, mainFont(w, ms));
  if (w.valSh) lv_obj_add_flag(w.valSh, LV_OBJ_FLAG_IGNORE_LAYOUT);
  if (w.view == "hm_date") {
    w.sub = mkLabel(w.box, subFont(w, ms), w.st.color2);
    styleLabel(w, w.sub);
  }
}

// ---------- Werte setzen ----------
static void setFrac(W &w, double pct) {
  int32_t v = (int32_t)lround(pct * 10);
  if (v < 0) v = 0;
  if (v > 1000) v = 1000;
  bool anim = !g_theme.reduceMotion && w.an.number != "none";
  if (w.bar) lv_bar_set_value(w.bar, v, anim ? LV_ANIM_ON : LV_ANIM_OFF);
  if (w.arc) {
    if (anim && lv_arc_get_value(w.arc) != v) {
      lv_anim_t a;
      lv_anim_init(&a);
      lv_anim_set_var(&a, w.arc);
      lv_anim_set_values(&a, lv_arc_get_value(w.arc), v);
      lv_anim_set_duration(&a, w.an.numMs);
      lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
      lv_anim_set_exec_cb(&a, [](void *o, int32_t x) { lv_arc_set_value((lv_obj_t *)o, x); });
      lv_anim_start(&a);
    } else {
      lv_arc_set_value(w.arc, v);
    }
  }
}

static void flashChange(W &w) {
  if (g_theme.reduceMotion || w.an.change == "none" || !w.box) return;
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, w.val ? w.val : w.box);
  lv_anim_set_duration(&a, 450);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  if (w.an.change == "pulse") {
    lv_anim_set_values(&a, 280, 256);
    lv_anim_set_exec_cb(&a, [](void *o, int32_t v) { lv_obj_set_style_transform_scale((lv_obj_t *)o, v, 0); });
  } else {   // "flash"
    lv_anim_set_values(&a, 90, 255);
    lv_anim_set_exec_cb(&a, [](void *o, int32_t v) { lv_obj_set_style_opa((lv_obj_t *)o, v, 0); });
  }
  lv_anim_start(&a);
}

static void numExec(lv_anim_t *a, int32_t v) {
  W *w = (W *)a->var;
  w->shown = w->from + (w->to - w->from) * v / 1024.0;
  setText(*w, w->val, lay_grouped((uint64_t)llround(w->shown)));
  placeShadow(*w);
}

static void setNumber(W &w, double target) {
  if (isnan(w.shown) || g_theme.reduceMotion || w.an.number == "none" || target < w.shown) {
    w.shown = w.to = target;
    setText(w, w.val, lay_grouped((uint64_t)llround(target)));
    placeShadow(w);
    return;
  }
  if (target == w.to) return;
  w.from = w.shown;
  w.to = target;
  lv_anim_delete(&w, nullptr);
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, &w);
  lv_anim_set_values(&a, 0, 1024);
  lv_anim_set_duration(&a, w.an.numMs);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_set_custom_exec_cb(&a, numExec);
  lv_anim_start(&a);
}

static int64_t nowS() { return H.now ? H.now() : 0; }

static std::string untilText(int64_t epoch) {
  int64_t n = nowS();
  if (!n || !epoch) return "";
  return lay_duration(epoch - n);
}

static const char *WD[7] = {"Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag"};
static const char *MON[12] = {"Januar", "Februar", "März", "April", "Mai", "Juni", "Juli", "August", "September",
                              "Oktober", "November", "Dezember"};

static void updateClock(W &w, bool force) {
  int64_t n = nowS();
  if (!n) { setText(w, w.val, "--:--"); return; }
  time_t t = (time_t)n;
  struct tm tm;
  localtime_r(&t, &tm);
  char b[64];
  if (w.type == "time.date") {
    if (w.view == "short") snprintf(b, sizeof b, "%.2s %d.%d.", WD[tm.tm_wday], tm.tm_mday, tm.tm_mon + 1);
    else if (w.view == "weekday") snprintf(b, sizeof b, "%s", WD[tm.tm_wday]);
    else snprintf(b, sizeof b, "%s, %d. %s", WD[tm.tm_wday], tm.tm_mday, MON[tm.tm_mon]);
    setText(w, w.val, b);
    return;
  }
  if (w.view == "hms") snprintf(b, sizeof b, "%02d:%02d:%02d", tm.tm_hour, tm.tm_min, tm.tm_sec);
  else snprintf(b, sizeof b, "%02d:%02d", tm.tm_hour, tm.tm_min);
  setText(w, w.val, b);
  if (w.sub) {
    snprintf(b, sizeof b, "%s, %d. %s", WD[tm.tm_wday], tm.tm_mday, MON[tm.tm_mon]);
    setText(w, w.sub, b);
  }
  placeShadow(w);
  (void)force;
}

static void showMissing(W &w) {
  // Quelle fehlt (PC getrennt, kein WLAN, Wert nicht gemeldet): ehrlich "–" statt erfundener Zahl
  setText(w, w.val, "–");
  if (w.sub) setText(w, w.sub, "");
  if (w.bar) lv_bar_set_value(w.bar, 0, LV_ANIM_OFF);
  if (w.arc) lv_arc_set_value(w.arc, 0);
  if (w.img) lv_image_set_src(w.img, nullptr);
  if (w.dot && (w.view == "dot")) lv_obj_set_style_bg_color(w.dot, g_theme.dim, 0);
  w.shown = NAN;
}

static void updateW(W &w) {
  const std::string &t = w.type;
  if (t == "time.clock" || t == "time.date") return;   // im Sekundentakt
  if (t.compare(0, 5, "deco.") == 0 || t.compare(0, 4, "box.") == 0) return;

  std::string key = w.key;
  if (t == "pc.disk") key = "pc.disk" + std::to_string(w.index);
  if (t == "sc.button") key = "sc." + w.shortcut;
  const LayVal *v = lay_get(key.c_str());
  bool valid = v != nullptr;
  if (valid == w.seenValid && valid && v->ver == w.seenVer && t != "media.now" && t != "gp.next" && t != "claude.h5" &&
      t != "claude.d7")
    return;
  bool changed = valid && w.seenValid && v->ver != w.seenVer;
  w.seenValid = valid;
  w.seenVer = valid ? v->ver : 0;
  if (!valid) { showMissing(w); return; }

  if (t == "sc.button") {
    if (w.val) setText(w, w.val, v->text);
    uint32_t cp = (uint32_t)strtoul(v->text2.c_str(), nullptr, 16);
    if (w.dot) setText(w, w.dot, cp ? utf8(cp) : "");
    return;
  }
  if (t == "media.cover" || t == "media.now") {
    const LayVal *cv = lay_get("media.cover");
    const void *src = cv && cv->img && H.image ? H.image(cv->img) : nullptr;
    if (w.img && lv_image_get_src(w.img) != src) lv_image_set_src(w.img, src);
    if (t == "media.cover") return;
    setText(w, w.val, v->text);
    setText(w, w.sub, v->text2);
    const LayVal *p = lay_get("media.progress");
    if (w.bar) lv_bar_set_value(w.bar, p ? (int32_t)(p->num * 10) : 0, LV_ANIM_OFF);
    return;
  }
  if (t == "media.title") {
    setText(w, w.val, v->text);
    if (w.sub) setText(w, w.sub, v->text2);
    return;
  }
  if (t == "media.controls") {
    if (w.btn[1]) lv_label_set_text(lv_obj_get_child(w.btn[1], 0), v->num ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    return;
  }
  if (t == "fb.match") {
    const LayVal *tm = lay_get("fb.match.teams");
    setText(w, w.cap, tm ? tm->text : "");
    setText(w, w.sub, tm ? tm->text2 : "");
    char b[16];
    if (v->num >= 0) snprintf(b, sizeof b, "%d:%d", (int)v->num, (int)v->num2);
    else snprintf(b, sizeof b, "-:-");
    setText(w, w.val, b);
    const LayVal *s = lay_get("fb.match.status");
    const LayVal *live = lay_get("fb.match.live");
    if (w.dot) setText(w, w.dot, s ? (s->text2.empty() ? s->text : s->text + "  ·  " + s->text2) : "");
    lv_obj_set_style_text_color(w.val, live && live->num ? w.st.accent : w.st.color, 0);
    if (changed) flashChange(w);
    return;
  }
  if (t == "fb.next") {
    std::string s, line;
    int n = 0;
    for (char c : v->text + "\n") {
      if (c == '\n') { if (!line.empty() && n < w.count) { s += (n ? "\n" : "") + line; n++; } line.clear(); }
      else line += c;
    }
    setText(w, w.val, s.empty() ? "Keine Spiele" : s);
    return;
  }
  if (t == "gp.next") {
    if (w.cap) setText(w, w.cap, v->text);
    std::string u = v->num2 ? "LIVE" : untilText((int64_t)v->num);
    setText(w, w.val, u.empty() ? "" : (v->num2 ? u : "in " + u));
    setText(w, w.sub, v->text2);
    return;
  }

  // Zahlen / Prozente / Text / Wahrheitswerte
  switch (v->type) {
    case LT_PCT: {
      if (w.view == "graph" && w.chart) {
        if (changed || w.hist.empty()) {
          w.hist.push_back(v->num);
          if (w.hist.size() > 40) w.hist.erase(w.hist.begin());
          lv_chart_set_next_value(w.chart, w.ser, (int32_t)(v->num * 10));
        }
      }
      // Abo-Limit, dessen Fenster vorbei ist: alter Wert gilt nicht mehr, der neue kommt mit der naechsten
      // Antwort von Claude Code im Terminal
      bool isLimit = t == "claude.h5" || t == "claude.d7";
      if (isLimit && v->num2 > 0 && H.now && (double)H.now() >= v->num2) {
        setFrac(w, 0);
        setText(w, w.val, "–");
        if (w.sub) setText(w, w.sub, "zurückgesetzt");
        break;
      }
      setFrac(w, v->num);
      setText(w, w.val, v->text);
      std::string sub = v->text2;
      if (isLimit && v->num2 > 0) {
        std::string u = untilText((int64_t)v->num2);
        if (!u.empty()) sub = "Reset in " + u;
      }
      if (w.sub) setText(w, w.sub, sub);
      // Farbe nach Fuellstand (nur Limits): gruen / gelb / rot
      if ((t == "claude.h5" || t == "claude.d7") && (w.bar || w.arc)) {
        lv_color_t c = v->num >= 90 ? g_theme.err : v->num >= 70 ? g_theme.warn : w.st.accent;
        if (w.bar) lv_obj_set_style_bg_color(w.bar, c, LV_PART_INDICATOR);
        if (w.arc) lv_obj_set_style_arc_color(w.arc, c, LV_PART_INDICATOR);
      }
      break;
    }
    case LT_NUM: {
      const LayVal *hs = w.chart ? lay_get((key + ".hist").c_str()) : nullptr;
      if (hs && !hs->series.empty()) {
        float mx = 1;
        for (float f : hs->series) if (f > mx) mx = f;
        int n = hs->series.size();
        for (int i = 0; i < 40; i++) {
          int k = n - 40 + i;
          lv_chart_set_value_by_id(w.chart, w.ser, i, k >= 0 ? (int32_t)(hs->series[k] / mx * 1000) : 0);
        }
        lv_chart_refresh(w.chart);
      }
      if (w.arc) setFrac(w, v->num);   // Temperatur im Ring: 0..100 °C
      if (v->text.empty()) setNumber(w, v->num);
      else setText(w, w.val, v->text);
      if (w.sub) setText(w, w.sub, v->text2);
      break;
    }
    case LT_BOOL:
      if (w.dot) lv_obj_set_style_bg_color(w.dot, v->num ? w.st.accent : g_theme.err, 0);
      setText(w, w.val, v->text.empty() ? (v->num ? "Verbunden" : "Getrennt") : v->text);
      break;
    case LT_TEXT:
      if (t == "claude.state" && w.dot) {
        const LayVal *cv = lay_get("claude.state.code");
        int code = cv ? (int)cv->num : 0;
        lv_color_t c = code == 2 ? g_theme.warn : code == 1 ? g_theme.live : code == 3 ? g_theme.err : g_theme.dim;
        lv_obj_set_style_bg_color(w.dot, c, 0);
      }
      setText(w, w.val, v->text);
      if (w.sub) setText(w, w.sub, v->text2);
      break;
    default:
      setText(w, w.val, v->text);
  }
  placeShadow(w);
  if (changed) flashChange(w);
}

// ---------- Stil aus JSON ----------
static lv_color_t col(JsonVariantConst v, lv_color_t def) {
  lv_color_t c;
  return lay_color(v | "", c) ? c : def;
}

static void applyBox(lv_obj_t *b, JsonObjectConst s, bool card) {
  lv_color_t c;
  bool hasBg = lay_color(s["bg"] | "", c);
  lv_obj_set_style_bg_color(b, hasBg ? c : g_theme.panel, 0);
  int opa = s["bgOpa"] | (hasBg || card ? 100 : 0);
  lv_obj_set_style_bg_opa(b, (lv_opa_t)(opa * 255 / 100), 0);
  lv_color_t c2;
  if (lay_color(s["bg2"] | "", c2)) {
    lv_obj_set_style_bg_grad_color(b, c2, 0);
    const char *dir = s["grad"] | "ver";
    lv_obj_set_style_bg_grad_dir(b, !strcmp(dir, "hor") ? LV_GRAD_DIR_HOR : LV_GRAD_DIR_VER, 0);
  }
  lv_obj_set_style_radius(b, s["radius"] | g_theme.radius, 0);
  int bw = s["bw"] | 0;
  lv_obj_set_style_border_width(b, bw, 0);
  if (bw) {
    lv_obj_set_style_border_color(b, col(s["bc"], g_theme.panel3), 0);
    lv_obj_set_style_border_opa(b, (lv_opa_t)((s["bcOpa"] | 100) * 255 / 100), 0);
  }
  int sw = s["shadow"] | 0;
  if (sw > 30) sw = 30;   // grosse Schatten kosten auf dem ESP32 deutlich Bildrate
  lv_obj_set_style_shadow_width(b, sw, 0);
  if (sw) {
    lv_obj_set_style_shadow_color(b, col(s["sc"], lv_color_black()), 0);
    lv_obj_set_style_shadow_offset_x(b, s["sox"] | 0, 0);
    lv_obj_set_style_shadow_offset_y(b, s["soy"] | 4, 0);
    lv_obj_set_style_shadow_opa(b, (lv_opa_t)((s["sOpa"] | 50) * 255 / 100), 0);
  }
  int pad = s["pad"] | (card ? 8 : 0);
  lv_obj_set_style_pad_all(b, pad, 0);
  lv_obj_set_style_opa(b, (lv_opa_t)((s["opa"] | 100) * 255 / 100), 0);
}

static void readStyle(W &w, JsonObjectConst s) {
  w.st.font = (const char *)(s["font"] | "");
  w.st.weight = (const char *)(s["weight"] | "Bold");
  w.st.weight2 = (const char *)(s["weight2"] | "Medium");
  w.st.size = s["size"] | 0;
  w.st.size2 = s["size2"] | 0;
  w.st.color = col(s["color"], g_theme.text);
  w.st.color2 = col(s["color2"], g_theme.dim);
  w.st.accent = col(s["accent"], g_theme.accent);
  w.st.track = col(s["track"], g_theme.panel2);
  const char *al = s["align"] | "center";
  w.st.align = !strcmp(al, "left") ? 0 : !strcmp(al, "right") ? 2 : 1;
  w.st.ls = s["ls"] | 0;
  w.st.lh = s["lh"] | 0;
  const char *cs = s["case"] | "none";
  w.st.textCase = !strcmp(cs, "upper") ? 1 : !strcmp(cs, "lower") ? 2 : 0;
  w.st.tshadow = s["tshadow"] | false;
  w.st.tsColor = col(s["tsColor"], lv_color_black());
}

static void readAnim(W &w, JsonObjectConst a) {
  w.an.enter = (const char *)(a["enter"] | "none");
  w.an.exit = (const char *)(a["exit"] | "none");
  w.an.ease = (const char *)(a["ease"] | "out");
  w.an.loop = (const char *)(a["loop"] | "none");
  w.an.number = (const char *)(a["number"] | "smooth");
  w.an.change = (const char *)(a["change"] | "none");
  w.an.ms = a["ms"] | 400;
  w.an.delay = a["delay"] | 0;
  w.an.loopMs = a["loopMs"] | 1200;
  w.an.numMs = a["numMs"] | 700;
  w.an.intensity = a["intensity"] | 100;
  if (w.an.ms > 5000) w.an.ms = 5000;
  if (w.an.delay > 10000) w.an.delay = 10000;
  if (w.an.loopMs < 200) w.an.loopMs = 200;
  if (w.an.numMs > 5000) w.an.numMs = 5000;
}

// ---------- Animationen ----------
static void execOpa(void *o, int32_t v) { lv_obj_set_style_opa((lv_obj_t *)o, v, 0); }
static void execTy(void *o, int32_t v) { lv_obj_set_style_translate_y((lv_obj_t *)o, v, 0); }
static void execTx(void *o, int32_t v) { lv_obj_set_style_translate_x((lv_obj_t *)o, v, 0); }
static void execScale(void *o, int32_t v) { lv_obj_set_style_transform_scale((lv_obj_t *)o, v, 0); }
static void execScaleX(void *o, int32_t v) { lv_obj_set_style_transform_scale_x((lv_obj_t *)o, v, 0); }

static void runAnim(lv_obj_t *o, lv_anim_exec_xcb_t cb, int32_t a, int32_t b, int ms, int delay,
                    lv_anim_path_cb_t path, bool loop = false) {
  lv_anim_t x;
  lv_anim_init(&x);
  lv_anim_set_var(&x, o);
  lv_anim_set_values(&x, a, b);
  lv_anim_set_duration(&x, ms);
  lv_anim_set_delay(&x, delay);
  lv_anim_set_path_cb(&x, path);
  lv_anim_set_exec_cb(&x, cb);
  if (loop) {
    lv_anim_set_reverse_duration(&x, ms);
    lv_anim_set_repeat_count(&x, LV_ANIM_REPEAT_INFINITE);
  }
  lv_anim_start(&x);
}

static void pivotCenter(lv_obj_t *o) {
  lv_obj_set_style_transform_pivot_x(o, lv_pct(50), 0);
  lv_obj_set_style_transform_pivot_y(o, lv_pct(50), 0);
}

static void enterAnim(W &w) {
  if (g_theme.reduceMotion || editing) return;
  const std::string &e = w.an.enter;
  lv_obj_t *o = w.box;
  int ms = w.an.ms, dl = w.an.delay;
  int k = 24 * w.an.intensity / 100;
  auto p = easing(w.an.ease);
  if (e == "fade") { lv_obj_set_style_opa(o, 0, 0); runAnim(o, execOpa, 0, 255, ms, dl, p); }
  else if (e == "slide_up") { lv_obj_set_style_translate_y(o, k, 0); runAnim(o, execTy, k, 0, ms, dl, p); runAnim(o, execOpa, 0, 255, ms, dl, p); }
  else if (e == "slide_down") { lv_obj_set_style_translate_y(o, -k, 0); runAnim(o, execTy, -k, 0, ms, dl, p); runAnim(o, execOpa, 0, 255, ms, dl, p); }
  else if (e == "slide_left") { lv_obj_set_style_translate_x(o, k, 0); runAnim(o, execTx, k, 0, ms, dl, p); runAnim(o, execOpa, 0, 255, ms, dl, p); }
  else if (e == "slide_right") { lv_obj_set_style_translate_x(o, -k, 0); runAnim(o, execTx, -k, 0, ms, dl, p); runAnim(o, execOpa, 0, 255, ms, dl, p); }
  else if (e == "scale") { pivotCenter(o); runAnim(o, execScale, 256 - 128 * w.an.intensity / 100, 256, ms, dl, p); runAnim(o, execOpa, 0, 255, ms, dl, p); }
  else if (e == "bounce") { pivotCenter(o); runAnim(o, execScale, 128, 256, ms, dl, lv_anim_path_overshoot); }
  else if (e == "flip") { pivotCenter(o); runAnim(o, execScaleX, 0, 256, ms, dl, p); }
}

static void loopAnim(W &w) {
  if (g_theme.reduceMotion || editing || w.an.loop == "none") return;
  int ms = w.an.loopMs / 2;
  int k = w.an.intensity;
  if (w.an.loop == "pulse") { pivotCenter(w.box); runAnim(w.box, execScale, 256, 256 + 20 * k / 100, ms, w.an.delay + w.an.ms, lv_anim_path_ease_in_out, true); }
  else if (w.an.loop == "blink") runAnim(w.box, execOpa, 255, 255 - 180 * k / 100, ms, w.an.delay + w.an.ms, lv_anim_path_ease_in_out, true);
  else if (w.an.loop == "float") runAnim(w.box, execTy, 0, -6 * k / 100, ms, w.an.delay + w.an.ms, lv_anim_path_ease_in_out, true);
}

// ---------- Aufbau ----------
static W *findW(const std::string &id) {
  for (W *w : ws) if (w->id == id) return w;
  return nullptr;
}

static void buildWidget(W &w, lv_obj_t *parent, JsonObjectConst o, bool inFlex) {
  w.box = lv_obj_create(parent);
  lv_obj_remove_flag(w.box, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(w.box, LV_OBJ_FLAG_CLICKABLE);
  int x = o["x"] | 0, y = o["y"] | 0, wd = o["w"] | w.def->w, ht = o["h"] | w.def->h;
  if (wd < w.def->minW) wd = w.def->minW;
  if (ht < w.def->minH) ht = w.def->minH;
  lv_obj_set_size(w.box, wd, ht);
  if (!inFlex) lv_obj_set_pos(w.box, x, y);
  if (inFlex && (o["opt"]["grow"] | false)) lv_obj_set_flex_grow(w.box, 1);
  bool card = !(w.type.compare(0, 5, "deco.") == 0 || w.type == "time.clock" || w.type == "time.date" ||
                w.type.compare(0, 4, "box.") == 0);
  JsonObjectConst s = o["style"];
  applyBox(w.box, s, card);
  readStyle(w, s);
  readAnim(w, o["anim"]);
  JsonObjectConst opt = o["opt"];
  w.caption = (const char *)(opt["caption"] | "");
  w.text = (const char *)(opt["text"] | "");
  w.icon = (const char *)(opt["icon"] | "");
  w.shortcut = (const char *)(opt["shortcut"] | "");
  w.index = opt["index"] | 0;
  w.count = opt["count"] | 3;
  if (w.count < 1) w.count = 1;
  if (w.count > 8) w.count = 8;
  lv_obj_update_layout(w.box);

  const std::string &t = w.type, &v = w.view;
  if (t == "time.clock") buildClock(w);
  else if (t == "time.date") buildText(w, false);
  else if (t == "deco.text") { buildText(w, false); lv_label_set_long_mode(w.val, LV_LABEL_LONG_MODE_WRAP); setText(w, w.val, w.text); }
  else if (t == "deco.shape") { if (v == "circle") lv_obj_set_style_radius(w.box, LV_RADIUS_CIRCLE, 0); if (!(s["bg"] | (const char *)nullptr)) { lv_obj_set_style_bg_color(w.box, g_theme.panel2, 0); lv_obj_set_style_bg_opa(w.box, LV_OPA_COVER, 0);} }
  else if (t == "deco.line") { if (!(s["bg"] | (const char *)nullptr)) lv_obj_set_style_bg_color(w.box, g_theme.panel3, 0); lv_obj_set_style_bg_opa(w.box, LV_OPA_COVER, 0); lv_obj_set_style_radius(w.box, 1, 0); }
  else if (t == "deco.icon") {
    int ms = w.st.size ? w.st.size : (lv_obj_get_content_height(w.box) * 7 / 10);
    w.val = mkLabel(w.box, fontFor(w.st.font, w.st.weight, ms), w.st.color);
    lv_obj_align(w.val, w.st.align == 0 ? LV_ALIGN_LEFT_MID : w.st.align == 2 ? LV_ALIGN_RIGHT_MID : LV_ALIGN_CENTER, 0, 0);
    setText(w, w.val, utf8((uint32_t)strtoul(w.icon.c_str(), nullptr, 16)));
  }
  else if (t == "box.row" || t == "box.col") {
    lv_obj_set_flex_flow(w.box, t == "box.row" ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    const char *j = opt["justify"] | "start";
    lv_flex_align_t ja = !strcmp(j, "center") ? LV_FLEX_ALIGN_CENTER : !strcmp(j, "end") ? LV_FLEX_ALIGN_END
                         : !strcmp(j, "between") ? LV_FLEX_ALIGN_SPACE_BETWEEN : !strcmp(j, "evenly") ? LV_FLEX_ALIGN_SPACE_EVENLY
                         : LV_FLEX_ALIGN_START;
    const char *c = opt["cross"] | "center";
    lv_flex_align_t ca = !strcmp(c, "start") ? LV_FLEX_ALIGN_START : !strcmp(c, "end") ? LV_FLEX_ALIGN_END : LV_FLEX_ALIGN_CENTER;
    lv_obj_set_flex_align(w.box, ja, ca, ca);
    int gap = opt["gap"] | 8;
    lv_obj_set_style_pad_row(w.box, gap, 0);
    lv_obj_set_style_pad_column(w.box, gap, 0);
  }
  else if (t == "media.now") buildMedia(w, v == "compact");
  else if (t == "media.cover") buildCover(w);
  else if (t == "media.title") buildText(w, v != "title");
  else if (t == "media.controls") buildControls(w);
  else if (t == "fb.match") buildMatch(w, v == "compact");
  else if (t == "fb.next") buildList(w);
  else if (t == "gp.next") buildGp(w, v == "countdown");
  else if (t == "sc.button") buildButton(w, v == "icon");
  else if (v == "bar") buildBar(w);
  else if (v == "ring") buildRing(w);
  else if (v == "graph") buildGraph(w);
  else if (v == "dot") buildDot(w);
  else if (v == "text") buildText(w, w.def && !strcmp(w.def->dtype, "text") && t != "pc.uptime" && t != "pc.window" ? true : t == "claude.state");
  else buildNumberLike(w, v == "labeled" || !w.caption.empty());

  if (o["hidden"] | false) lv_obj_add_flag(w.box, LV_OBJ_FLAG_HIDDEN);
  enterAnim(w);
  loopAnim(w);
  if (t == "time.clock" || t == "time.date") updateClock(w, true);
  else updateW(w);
}

void lay_init(const LayHost &host) { H = host; }

static void deleteRootLater(lv_obj_t *old, int ms) {
  if (!old) return;
  if (ms <= 0) { lv_obj_delete(old); return; }
  lv_obj_delete_delayed(old, ms);
}

void lay_clear() {
  for (W *w : ws) {
    lv_anim_delete(w, nullptr);
    delete w;
  }
  ws.clear();
  if (root) {
    lv_anim_delete(root, nullptr);
    lv_obj_delete(root);
  }
  root = nullptr;
}

bool lay_load(lv_obj_t *parent, const char *json, size_t len, std::string *err) {
  JsonDocument doc;
  DeserializationError e = deserializeJson(doc, json, len);
  if (e) { if (err) *err = std::string("JSON: ") + e.c_str(); return false; }
  JsonObjectConst L = doc.as<JsonObjectConst>();
  if ((L["schema"] | 0) != 1) { if (err) *err = "Unbekannte Layout-Version"; return false; }
  JsonArrayConst list = L["widgets"];
  if (list.isNull()) { if (err) *err = "Keine Widgets"; return false; }

  // Theme (vom PC eingebettet)
  JsonObjectConst th = L["themeData"];
  if (!th.isNull()) {
    std::string s;
    serializeJson(th, s);
    LayTheme nt;
    if (lay_theme_from_json(s.c_str(), s.size(), nt)) lay_theme_apply(nt);
  }

  // altes Layout mit Ausblend-Animation entfernen
  int exitMs = 0;
  if (root && !g_theme.reduceMotion && !editing) {
    for (W *w : ws) {
      if (w->an.exit == "fade") { runAnim(w->box, execOpa, 255, 0, w->an.ms, 0, lv_anim_path_ease_in); exitMs = std::max(exitMs, w->an.ms); }
      else if (w->an.exit == "slide_down") { runAnim(w->box, execTy, 0, 24, w->an.ms, 0, lv_anim_path_ease_in); runAnim(w->box, execOpa, 255, 0, w->an.ms, 0, lv_anim_path_ease_in); exitMs = std::max(exitMs, w->an.ms); }
      else if (w->an.exit == "scale") { pivotCenter(w->box); runAnim(w->box, execScale, 256, 128, w->an.ms, 0, lv_anim_path_ease_in); runAnim(w->box, execOpa, 255, 0, w->an.ms, 0, lv_anim_path_ease_in); exitMs = std::max(exitMs, w->an.ms); }
    }
  }
  lv_obj_t *old = root;
  for (W *w : ws) { lv_anim_delete(w, nullptr); delete w; }
  ws.clear();
  root = nullptr;
  if (old) {
    lv_obj_add_flag(old, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_add_state(old, LV_STATE_DISABLED);   // waehrend des Ausblendens nicht mehr antippbar
    deleteRootLater(old, exitMs);
  }

  area = (const char *)(L["area"] | "content");
  root = lv_obj_create(parent);
  plain(root);
  lv_obj_set_size(root, lv_pct(100), lv_pct(100));
  lv_obj_set_pos(root, 0, 0);
  lv_obj_set_style_clip_corner(root, false, 0);
  JsonObjectConst bg = L["bg"];
  lv_color_t c;
  if (lay_color(bg["color"] | "", c)) {
    lv_obj_set_style_bg_color(root, c, 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_color_t c2;
    if (lay_color(bg["color2"] | "", c2)) {
      lv_obj_set_style_bg_grad_color(root, c2, 0);
      lv_obj_set_style_bg_grad_dir(root, !strcmp(bg["dir"] | "ver", "hor") ? LV_GRAD_DIR_HOR : LV_GRAD_DIR_VER, 0);
    }
  }

  // erst Container, dann der Rest (Reihenfolge = z-Reihenfolge, Container-Kinder in ihrer Liste)
  std::vector<JsonObjectConst> items;
  for (JsonObjectConst o : list) items.push_back(o);
  std::stable_sort(items.begin(), items.end(), [](JsonObjectConst a, JsonObjectConst b) { return (a["z"] | 0) < (b["z"] | 0); });
  int skipped = 0;
  for (int pass = 0; pass < 2; pass++) {
    for (JsonObjectConst o : items) {
      const char *type = o["type"] | "";
      const char *in = o["in"] | "";
      bool child = *in;
      if ((pass == 0) == child) continue;
      const LayDef *d = lay_def(type);
      if (!d) { skipped++; continue; }   // unbekannter Typ (neuere Editor-Version): auslassen
      W *w = new W();
      w->id = (const char *)(o["id"] | "");
      w->type = type;
      w->def = d;
      w->key = d->key;
      w->in = in;
      std::string view = (const char *)(o["view"] | "");
      // Darstellung muss zum Widget passen, sonst die erste
      std::string views = d->views;
      bool ok = false;
      size_t p = 0;
      std::string first;
      while (p < views.size()) {
        size_t q = views.find('|', p);
        std::string item = views.substr(p, q == std::string::npos ? std::string::npos : q - p);
        std::string id = item.substr(0, item.find(':'));
        if (first.empty()) first = id;
        if (id == view) ok = true;
        if (q == std::string::npos) break;
        p = q + 1;
      }
      w->view = ok ? view : first;
      lv_obj_t *par = root;
      if (child) {
        W *cw = findW(in);
        if (!cw || cw->type.compare(0, 4, "box.")) { delete w; skipped++; continue; }
        par = cw->box;
      }
      ws.push_back(w);
      buildWidget(*w, par, o, child);
    }
  }
  if (err) *err = skipped ? std::to_string(skipped) + " Widget(s) unbekannt und ausgelassen" : "";
  lastSecond = -1;
  return true;
}

void lay_tick() {
  if (!root) return;
  static uint32_t seenData = 0;
  uint32_t dv = lay_data_version();
  int64_t n = nowS();
  bool newSecond = n != lastSecond;
  if (dv == seenData && !newSecond) return;
  seenData = dv;
  for (W *w : ws) {
    if (w->type == "time.clock" || w->type == "time.date") { if (newSecond) updateClock(*w, false); }
    else updateW(*w);
  }
  lastSecond = n;
}

bool lay_loaded() { return root != nullptr; }
const char *lay_area() { return area.c_str(); }
int lay_widget_count() { return (int)ws.size(); }

std::string lay_geometry_json() {
  std::string o = "[";
  if (root) lv_obj_update_layout(root);
  for (size_t i = 0; i < ws.size(); i++) {
    lv_area_t a;
    lv_obj_get_coords(ws[i]->box, &a);
    char b[160];
    snprintf(b, sizeof b, "%s{\"id\":\"%s\",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d}", i ? "," : "", ws[i]->id.c_str(),
             (int)a.x1, (int)a.y1, (int)(a.x2 - a.x1 + 1), (int)(a.y2 - a.y1 + 1));
    o += b;
  }
  return o + "]";
}
