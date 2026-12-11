#include "notify_ui.h"
#include <vector>
#include "pclink.h"
#include "fonts.h"
#include "icons.h"
#include "theme.h"
#include "board_pins.h"
#include "claude_alert.h"
#include "perm_ui.h"

static const int W = 272, H = 50, GAP = 4, MAX_N = 3;
static const int X = LCD_W - W - 6;
static const int Y0 = TOP_H + 34;   // unter Kopfzeile und Tab-Leiste der Ansichten

struct Item {
  lv_obj_t *card;
  lv_obj_t *img;      // nullptr = Symbol statt Bild
  String key;
  uint32_t until;
  uint32_t imgId;
  bool imgShown;
  void (*onTap)(const String &);
  String arg;
  lv_obj_t *title, *text;
};
static std::vector<Item> items;   // [0] = neueste (oben)

// ---------- Animationen ----------
static void animY(lv_obj_t *o, int to) {
  int from = lv_obj_get_y(o);
  if (from == to) return;
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, o);
  lv_anim_set_values(&a, from, to);
  lv_anim_set_duration(&a, 220);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_set_exec_cb(&a, [](void *v, int32_t y) { lv_obj_set_y((lv_obj_t *)v, y); });
  lv_anim_start(&a);
}

static void slideIn(lv_obj_t *o) {
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, o);
  lv_anim_set_values(&a, 0, 256);
  lv_anim_set_duration(&a, 260);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_set_exec_cb(&a, [](void *v, int32_t p) {
    lv_obj_t *c = (lv_obj_t *)v;
    lv_obj_set_style_translate_x(c, (W + 10) * (256 - p) / 256, 0);
    lv_obj_set_style_opa(c, (lv_opa_t)(p > 255 ? 255 : p), 0);
  });
  lv_anim_start(&a);
}

static void slideOut(lv_obj_t *o) {
  lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, o);
  lv_anim_set_values(&a, 256, 0);
  lv_anim_set_duration(&a, 200);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
  lv_anim_set_exec_cb(&a, [](void *v, int32_t p) {
    lv_obj_t *c = (lv_obj_t *)v;
    lv_obj_set_style_translate_x(c, 40 * (256 - p) / 256, 0);
    lv_obj_set_style_opa(c, (lv_opa_t)(p > 255 ? 255 : p), 0);
  });
  lv_anim_set_completed_cb(&a, [](lv_anim_t *an) { lv_obj_delete_async((lv_obj_t *)an->var); });
  lv_anim_start(&a);
}

static void relayout() {
  for (size_t i = 0; i < items.size(); i++) animY(items[i].card, Y0 + (int)i * (H + GAP));
}

static void closeAt(size_t i) {
  if (i >= items.size()) return;
  lv_anim_delete(items[i].card, nullptr);
  slideOut(items[i].card);
  items.erase(items.begin() + i);
  relayout();
}

static int indexOf(lv_obj_t *card) {
  for (size_t i = 0; i < items.size(); i++) if (items[i].card == card) return (int)i;
  return -1;
}

static void setImage(Item &it) {
  const lv_image_dsc_t *d = pclink_image(it.imgId);
  if (!d || !it.img) return;
  lv_image_set_src(it.img, d);
  // Bilder kommen in beliebiger Groesse (z.B. 136 px Cover) -> auf 36 px skalieren
  uint32_t s = d->header.w ? 36 * 256 / d->header.w : 256;
  lv_image_set_scale(it.img, s);
  it.imgShown = true;
}

// ---------- oeffentlich ----------
void notify_push(const Notify &n) {
  // gleiche Meldung (key) ersetzen
  if (n.key.length()) {
    for (size_t i = 0; i < items.size(); i++) {
      if (items[i].key == n.key) { closeAt(i); break; }
    }
  }
  while ((int)items.size() >= MAX_N) closeAt(items.size() - 1);   // aelteste weg

  lv_obj_t *c = lv_obj_create(lv_layer_top());
  lv_obj_set_size(c, W, H);
  lv_obj_set_pos(c, X, Y0);
  lv_obj_set_style_bg_color(c, COL_PANEL2, 0);
  lv_obj_set_style_bg_color(c, COL_PANEL3, LV_STATE_PRESSED);
  lv_obj_set_style_radius(c, 10, 0);
  lv_obj_set_style_border_side(c, LV_BORDER_SIDE_LEFT, 0);
  lv_obj_set_style_border_width(c, 4, 0);
  lv_obj_set_style_border_color(c, n.color, 0);
  lv_obj_set_style_shadow_width(c, 14, 0);
  lv_obj_set_style_shadow_color(c, lv_color_black(), 0);
  lv_obj_set_style_shadow_opa(c, LV_OPA_50, 0);
  lv_obj_set_style_pad_all(c, 0, 0);
  lv_obj_set_style_opa(c, 0, 0);
  lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);

  Item it{c, nullptr, n.key, millis() + n.durMs, n.imgId, false, n.onTap, n.arg, nullptr, nullptr};

  // Bild oder Symbol
  if (n.imgId) {
    it.img = lv_image_create(c);
    lv_obj_set_size(it.img, 36, 36);
    lv_obj_set_pos(it.img, 10, 7);
    lv_image_set_inner_align(it.img, LV_IMAGE_ALIGN_CENTER);
    lv_obj_set_style_radius(it.img, 18, 0);
    lv_obj_set_style_clip_corner(it.img, true, 0);
    lv_obj_set_style_bg_color(it.img, COL_PANEL3, 0);
    lv_obj_set_style_bg_opa(it.img, LV_OPA_COVER, 0);
  } else {
    lv_obj_t *ic = lv_obj_create(c);
    lv_obj_set_size(ic, 36, 36);
    lv_obj_set_pos(ic, 10, 7);
    lv_obj_set_style_radius(ic, 18, 0);
    lv_obj_set_style_bg_color(ic, n.color, 0);
    lv_obj_set_style_bg_opa(ic, LV_OPA_30, 0);
    lv_obj_set_style_border_width(ic, 0, 0);
    lv_obj_remove_flag(ic, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(ic, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *il = lv_label_create(ic);
    lv_obj_set_style_text_font(il, F18, 0);
    lv_obj_set_style_text_color(il, n.color, 0);
    lv_label_set_text(il, n.icon);
    lv_obj_center(il);
  }

  int subW = 0;
  if (n.sub.length()) {
    lv_obj_t *sl = lv_label_create(c);
    lv_obj_set_style_text_font(sl, F14, 0);
    lv_obj_set_style_text_color(sl, COL_DIM, 0);
    lv_label_set_text(sl, tr(n.sub).c_str());
    lv_label_set_long_mode(sl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_max_width(sl, 100, 0);
    lv_obj_align(sl, LV_ALIGN_TOP_RIGHT, -8, 5);
    lv_obj_update_layout(sl);
    subW = lv_obj_get_width(sl) + 8;
  }
  lv_obj_t *tl = lv_label_create(c);
  lv_obj_set_style_text_font(tl, F14, 0);
  lv_obj_set_style_text_color(tl, COL_TEXT, 0);
  lv_label_set_text(tl, tr(n.title).c_str());
  lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(tl, W - 56 - 8 - subW);
  lv_obj_set_pos(tl, 54, 5);
  it.title = tl;

  lv_obj_t *xl = lv_label_create(c);
  lv_obj_set_style_text_font(xl, F14, 0);
  lv_obj_set_style_text_color(xl, COL_DIM, 0);
  lv_label_set_text(xl, tr(n.text).c_str());
  lv_label_set_long_mode(xl, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(xl, W - 56 - 8);
  lv_obj_set_pos(xl, 54, 25);
  it.text = xl;

  lv_obj_add_event_cb(c, [](lv_event_t *e) {
    int i = indexOf((lv_obj_t *)lv_event_get_current_target(e));
    if (i < 0) return;
    void (*tap)(const String &) = items[i].onTap;
    String arg = items[i].arg;
    closeAt(i);
    if (tap) tap(arg);
  }, LV_EVENT_CLICKED, nullptr);

  items.insert(items.begin(), it);
  setImage(items[0]);
  slideIn(c);
  relayout();
}

bool notify_update(const Notify &n) {
  for (auto &it : items) {
    if (it.key != n.key || !n.key.length()) continue;
    lv_label_set_text(it.title, tr(n.title).c_str());
    lv_label_set_text(it.text, tr(n.text).c_str());
    return true;
  }
  return false;
}

void notify_loop() {
  uint32_t now = millis();
  for (size_t i = 0; i < items.size();) {
    if ((int32_t)(now - items[i].until) >= 0) { closeAt(i); continue; }
    if (items[i].imgId && !items[i].imgShown) setImage(items[i]);   // Bild kam nach der Meldung
    i++;
  }
}

// ---------- vom PC: {"t":"ntf","k":"discord","key":"...","ti":"...","tx":"...","sub":"...","img":id,"dur":ms,"act":"claude"} ----------
static void (*actClaude)(const String &) = nullptr;

static void onNtf(JsonObjectConst m) {
  Notify n;
  const char *k = m["k"] | "";
  n.key = m["key"] | "";
  n.title = m["ti"] | "";
  n.text = m["tx"] | "";
  n.sub = m["sub"] | "";
  n.imgId = m["img"] | 0;
  n.durMs = constrain((uint32_t)(m["dur"] | 7000), 2000u, 60000u);
  if (!strcmp(k, "discord")) { n.color = COL_DISCORD; n.icon = ICON_DISCORD; }
  else if (!strcmp(k, "claude")) { n.color = COL_CLAUDE; n.icon = ICON_ROBOT; }
  else if (!strcmp(k, "claude-wait")) { n.color = COL_WARN; n.icon = ICON_WAIT; }
  else if (!strcmp(k, "claude-err")) { n.color = COL_ERR; n.icon = ICON_ROBOT; }
  else if (!strcmp(k, "football")) { n.color = COL_FB; n.icon = ICON_FOOTBALL; }
  else { n.color = COL_PC; n.icon = ICON_PC; }
  // Claude-Meldungen als grosser Hinweis in der Bildschirmmitte (Genehmigungsdialog hat Vorrang)
  bool clWait = !strcmp(k, "claude-wait"), clDone = !strcmp(k, "claude"), clErr = !strcmp(k, "claude-err");
  if (clWait && perm_showing()) return;
  if (clWait || clDone || clErr) {
    clalert_show(clWait ? CLA_WAIT : clErr ? CLA_ERR : CLA_DONE, n.title, n.text, n.sub, n.key);
    return;
  }
  const char *act = m["act"] | "";
  if (!strcmp(act, "claude")) { n.onTap = actClaude; n.arg = n.key; }
  notify_push(n);
}

void notify_set_claude_action(void (*fn)(const String &)) { actClaude = fn; }

void notify_begin() { pclink_on("ntf", onNtf); }
