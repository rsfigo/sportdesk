#include "claude_alert.h"
#include <lvgl.h>
#include "board_pins.h"
#include "claude_ui.h"
#include "fonts.h"
#include "icons.h"
#include "perm_ui.h"
#include "settings.h"
#include "theme.h"
#include "ui.h"

static lv_obj_t *back = nullptr;   // ganzer Bildschirm: abgedunkelt, farbiger Rahmen pulsiert
static ClAlertKind shownKind;
static uint32_t shownAt = 0, until = 0;
static uint32_t waitGoneSince = 0;
static String shownKey;

static const uint32_t DONE_MS = 45000, ERR_MS = 60000, WAIT_MAX_MS = 15 * 60000;

static void closeAlert() {
  if (!back) return;
  lv_anim_delete(back, nullptr);
  lv_obj_delete(back);
  back = nullptr;
}

static void pulse(void *o, int32_t v) { lv_obj_set_style_border_opa((lv_obj_t *)o, v, 0); }

static lv_obj_t *button(lv_obj_t *parent, const char *text, lv_color_t bg, lv_color_t fg, int w) {
  lv_obj_t *b = lv_button_create(parent);
  lv_obj_set_size(b, w, 40);
  lv_obj_set_style_bg_color(b, bg, 0);
  lv_obj_set_style_radius(b, 10, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_t *l = lv_label_create(b);
  lv_obj_set_style_text_font(l, F18, 0);
  lv_obj_set_style_text_color(l, fg, 0);
  lv_label_set_text(l, tr(text).c_str());
  lv_obj_center(l);
  return b;
}

void clalert_show(ClAlertKind kind, const String &title, const String &text, const String &sub, const String &key) {
  closeAlert();
  shownKey = key;
  shownKind = kind;
  shownAt = millis();
  waitGoneSince = 0;
  until = shownAt + (kind == CLA_WAIT ? WAIT_MAX_MS : kind == CLA_ERR ? ERR_MS : DONE_MS);
  lv_color_t col = kind == CLA_WAIT ? COL_WARN : kind == CLA_ERR ? COL_ERR : COL_LIVE;

  back = lv_obj_create(lv_layer_top());
  lv_obj_set_size(back, LCD_W, LCD_H);
  lv_obj_set_pos(back, 0, 0);
  lv_obj_set_style_bg_color(back, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(back, LV_OPA_60, 0);
  lv_obj_set_style_radius(back, 0, 0);
  lv_obj_set_style_pad_all(back, 0, 0);
  lv_obj_set_style_border_width(back, 8, 0);
  lv_obj_set_style_border_color(back, col, 0);
  lv_obj_remove_flag(back, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(back, [](lv_event_t *) { closeAlert(); }, LV_EVENT_CLICKED, nullptr);   // daneben tippen = OK

  // Rahmen pulsiert, damit man es auch aus dem Augenwinkel sieht
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, back);
  lv_anim_set_values(&a, LV_OPA_COVER, LV_OPA_20);
  lv_anim_set_duration(&a, 650);
  lv_anim_set_reverse_duration(&a, 650);
  lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
  lv_anim_set_exec_cb(&a, pulse);
  lv_anim_start(&a);

  lv_obj_t *c = lv_obj_create(back);
  lv_obj_set_size(c, 380, 176);
  lv_obj_center(c);
  lv_obj_set_style_bg_color(c, COL_PANEL2, 0);
  lv_obj_set_style_radius(c, 14, 0);
  lv_obj_set_style_border_width(c, 2, 0);
  lv_obj_set_style_border_color(c, col, 0);
  lv_obj_set_style_pad_all(c, 14, 0);
  lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);   // Tap auf die Karte schliesst nicht

  const char *ic = kind == CLA_WAIT ? ICON_WAIT : kind == CLA_ERR ? ICON_ROBOT : LV_SYMBOL_OK;
  lv_obj_t *icon = lv_label_create(c);
  lv_obj_set_style_text_font(icon, F24, 0);
  lv_obj_set_style_text_color(icon, col, 0);
  lv_label_set_text(icon, ic);
  lv_obj_set_pos(icon, 0, 0);

  lv_obj_t *t = lv_label_create(c);
  lv_obj_set_style_text_font(t, F24, 0);
  lv_obj_set_style_text_color(t, COL_TEXT, 0);
  lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(t, 310);
  lv_label_set_text(t, tr(title).c_str());
  lv_obj_set_pos(t, 38, 0);

  lv_obj_t *s = lv_label_create(c);
  lv_obj_set_style_text_font(s, F18, 0);
  lv_obj_set_style_text_color(s, col, 0);
  lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(s, 348);
  lv_label_set_text(s, tr(sub).c_str());
  lv_obj_set_pos(s, 0, 36);

  lv_obj_t *d = lv_label_create(c);
  lv_obj_set_style_text_font(d, F14, 0);
  lv_obj_set_style_text_color(d, COL_DIM, 0);
  lv_label_set_long_mode(d, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_size(d, 348, 38);
  lv_label_set_text(d, tr(text).c_str());
  lv_obj_set_pos(d, 0, 62);

  lv_obj_t *open = button(c, "Claude öffnen", col, lv_color_black(), 200);
  lv_obj_align(open, LV_ALIGN_BOTTOM_LEFT, 0, 0);
  lv_obj_add_event_cb(open, [](lv_event_t *) {
    ui_open_claude(shownKey);   // am PC: Fenster der Sitzung nach vorn; am Display: Claude-Tab
    closeAlert();
  }, LV_EVENT_CLICKED, nullptr);
  lv_obj_t *ok = button(c, "OK", COL_PANEL3, COL_TEXT, 130);
  lv_obj_align(ok, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
  lv_obj_add_event_cb(ok, [](lv_event_t *) { closeAlert(); }, LV_EVENT_CLICKED, nullptr);

  Serial.printf("Claude-Hinweis: %s\n", title.c_str());
}

void clalert_loop() {
  if (!back) return;
  uint32_t now = millis();
  if ((int32_t)(now - until) >= 0) { closeAlert(); return; }
  // Genehmigungsdialog hat Vorrang (er liegt sonst unter dem Hinweis)
  if (perm_showing()) { closeAlert(); return; }
  // "wartet": schliessen, sobald keine Sitzung mehr wartet (z.B. am PC beantwortet).
  // Die Statusliste kommt evtl. kurz nach der Meldung -> 3 s Schonfrist, dann 2 s stabil "nicht mehr wartend".
  if (shownKind == CLA_WAIT && now - shownAt > 3000) {
    if (clui_waiting()) waitGoneSince = 0;
    else if (!waitGoneSince) waitGoneSince = now;
    else if (now - waitGoneSince > 2000) closeAlert();
  }
}

void clalert_demo(const String &kind) {
  if (kind == "wait")
    clalert_show(CLA_WAIT, "Claude wartet auf dich", "Darf ich den Befehl ausführen: pio run -t upload?", "screen");
  else if (kind == "err")
    clalert_show(CLA_ERR, "Claude: Fehler", "API-Fehler (Demo)", "screen");
  else
    clalert_show(CLA_DONE, "Claude ist fertig", "screen - nach 3 min", "screen");
}
