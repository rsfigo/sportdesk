// Genehmigungsanfrage von Claude Code: Erlauben / Ablehnen am Display.
// Die Antwort traegt die ID der Anfrage (vom PC zufaellig vergeben) und gilt nur fuer genau diese.
// Ohne Antwort laeuft die Zeit ab und Claude Code fragt ganz normal am PC.
#include "perm_ui.h"
#include <Arduino.h>
#include <lvgl.h>
#include <vector>
#include "pclink.h"
#include "fonts.h"
#include "icons.h"
#include "theme.h"
#include "board_pins.h"

struct PermReq {
  String id, tool, text, desc, sub;
  uint32_t deadline;   // millis()
};
static std::vector<PermReq> queue;

static lv_obj_t *back = nullptr;   // abgedunkelter Hintergrund + Karte, nullptr = keine Anfrage sichtbar
static lv_obj_t *lblCount, *btnAllow, *btnDeny;
static String shownId;
static uint32_t shownAt = 0;
static bool armed = false;
static const uint32_t ARM_MS = 800;   // Knoepfe erst danach aktiv: kein versehentliches Freigeben

static lv_obj_t *label(lv_obj_t *p, const lv_font_t *f, lv_color_t c, const String &t) {
  lv_obj_t *l = lv_label_create(p);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, c, 0);
  lv_label_set_text(l, tr(t).c_str());
  return l;
}

bool perm_showing() { return back != nullptr; }

static void closeShown() {
  if (back) lv_obj_delete(back);
  back = nullptr;
  shownId = "";
}

static void answer(bool ok) {
  if (!back || !armed) return;
  String id = shownId;
  pclink_send_json(String("{\"t\":\"perm_ans\",\"id\":\"") + id + "\",\"ok\":" + (ok ? "true" : "false") + "}");
  for (size_t i = 0; i < queue.size(); i++) if (queue[i].id == id) { queue.erase(queue.begin() + i); break; }
  closeShown();
}

static lv_obj_t *button(lv_obj_t *p, const char *text, lv_color_t col, bool ok) {
  lv_obj_t *b = lv_button_create(p);
  lv_obj_set_size(b, 196, 42);
  lv_obj_set_style_radius(b, 21, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_set_style_bg_color(b, col, 0);
  lv_obj_set_style_bg_color(b, COL_PANEL3, LV_STATE_DISABLED);
  lv_obj_t *l = label(b, F18, COL_TEXT, text);
  lv_obj_center(l);
  lv_obj_add_event_cb(b, [](lv_event_t *e) { answer(lv_event_get_user_data(e) != nullptr); }, LV_EVENT_CLICKED,
                      ok ? (void *)1 : nullptr);
  lv_obj_add_state(b, LV_STATE_DISABLED);
  return b;
}

static void show(const PermReq &r) {
  closeShown();
  shownId = r.id;
  shownAt = millis();
  armed = false;

  back = lv_obj_create(lv_layer_top());
  lv_obj_set_size(back, LCD_W, LCD_H);
  lv_obj_set_pos(back, 0, 0);
  lv_obj_set_style_bg_color(back, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(back, LV_OPA_60, 0);
  lv_obj_set_style_border_width(back, 0, 0);
  lv_obj_set_style_radius(back, 0, 0);
  lv_obj_set_style_pad_all(back, 0, 0);
  lv_obj_remove_flag(back, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);   // Taps neben die Karte gehen nirgendwohin

  lv_obj_t *c = lv_obj_create(back);
  lv_obj_set_size(c, LCD_W - 24, LCD_H - 20);
  lv_obj_center(c);
  lv_obj_set_style_bg_color(c, COL_PANEL, 0);
  lv_obj_set_style_border_color(c, COL_WARN, 0);
  lv_obj_set_style_border_width(c, 2, 0);
  lv_obj_set_style_radius(c, 12, 0);
  lv_obj_set_style_pad_all(c, 0, 0);
  lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
  const int CW = LCD_W - 24;

  lv_obj_t *ic = label(c, F18, COL_WARN, ICON_WAIT);
  lv_obj_set_pos(ic, 14, 10);
  lv_obj_t *t = label(c, F18, COL_TEXT, "Claude möchte " + (r.tool.length() ? r.tool : String("ein Werkzeug")) + " verwenden");
  lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(t, CW - 50);
  lv_obj_set_pos(t, 40, 9);
  lv_obj_t *s = label(c, F14, COL_DIM, r.sub.length() ? r.sub : String("Claude Code"));
  lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(s, CW - 50);
  lv_obj_set_pos(s, 40, 32);

  int y = 54;
  if (r.desc.length()) {
    lv_obj_t *d = label(c, F14, COL_TEXT, r.desc);
    lv_label_set_long_mode(d, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(d, CW - 28);
    lv_obj_set_pos(d, 14, y);
    y += 20;
  }
  // was genau: Befehl / Datei - scrollbar, falls lang
  lv_obj_t *box = lv_obj_create(c);
  lv_obj_set_pos(box, 12, y);
  lv_obj_set_size(box, CW - 24, 174 - y);
  lv_obj_set_style_bg_color(box, COL_BG, 0);
  lv_obj_set_style_border_width(box, 0, 0);
  lv_obj_set_style_radius(box, 8, 0);
  lv_obj_set_style_pad_all(box, 8, 0);
  lv_obj_set_scroll_dir(box, LV_DIR_VER);
  lv_obj_t *cmd = label(box, F14, COL_TEXT, r.text.length() ? r.text : String("(keine Details)"));
  lv_obj_set_width(cmd, lv_pct(100));
  lv_label_set_long_mode(cmd, LV_LABEL_LONG_MODE_WRAP);

  lblCount = label(c, F14, COL_DIM, "");
  lv_obj_set_pos(lblCount, 14, 180);

  btnDeny = button(c, LV_SYMBOL_CLOSE "  Ablehnen", COL_ERR, false);
  lv_obj_align(btnDeny, LV_ALIGN_BOTTOM_LEFT, 12, -8);
  btnAllow = button(c, LV_SYMBOL_OK "  Erlauben", lv_color_hex(0x1F9D55), true);
  lv_obj_align(btnAllow, LV_ALIGN_BOTTOM_RIGHT, -12, -8);
  // Karte etwas hoeher: Platz fuer Zeile + Knoepfe
  lv_obj_set_pos(lblCount, 14, LCD_H - 20 - 8 - 42 - 20);
}

// ---------- vom PC ----------
static void onPerm(JsonObjectConst m) {
  PermReq r;
  r.id = m["id"] | "";
  if (!r.id.length()) return;
  for (auto &q : queue) if (q.id == r.id) return;
  r.tool = m["tool"] | "";
  r.text = m["tx"] | "";
  r.desc = m["desc"] | "";
  r.sub = m["sub"] | "";
  r.deadline = millis() + (uint32_t)(m["to"] | 30) * 1000;
  queue.push_back(r);
}

static void onPermEnd(JsonObjectConst m) {
  String id = m["id"] | "";
  for (size_t i = 0; i < queue.size(); i++) if (queue[i].id == id) { queue.erase(queue.begin() + i); break; }
  if (id == shownId) closeShown();
}

void perm_begin() {
  pclink_on("perm", onPerm);
  pclink_on("perm_end", onPermEnd);
}

void perm_loop() {
  uint32_t now = millis();
  if (!pclink_connected()) queue.clear();   // ohne PC gibt es niemanden, der die Antwort braucht
  for (size_t i = 0; i < queue.size();) {
    if ((int32_t)(now - queue[i].deadline) >= 0) queue.erase(queue.begin() + i);
    else i++;
  }
  if (back) {   // angezeigte Anfrage noch offen?
    bool still = false;
    for (auto &q : queue) if (q.id == shownId) still = true;
    if (!still) closeShown();
  }
  if (!back && !queue.empty()) show(queue.front());
  if (!back) return;

  lv_obj_move_foreground(back);   // ueber neuen Benachrichtigungen bleiben
  if (!armed && now - shownAt >= ARM_MS) {
    armed = true;
    lv_obj_remove_state(btnAllow, LV_STATE_DISABLED);
    lv_obj_remove_state(btnDeny, LV_STATE_DISABLED);
  }
  const PermReq &r = queue.front();
  int32_t left = ((int32_t)(r.deadline - now) + 999) / 1000;
  String t = "Noch " + String(left) + " s – danach fragt Claude am PC";
  if (queue.size() > 1) t += "   ·   +" + String(queue.size() - 1) + " weitere";
  if (strcmp(lv_label_get_text(lblCount), t.c_str())) lv_label_set_text(lblCount, t.c_str());
}
