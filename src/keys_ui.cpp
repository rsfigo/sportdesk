// Shortcuts vom PC:
//   PC -> Display  {"t":"sc","items":[{"id":"k1","n":"Spotify","ic":61884,"c":"1DB954","cat":"Apps","cf":0}, ...],
//                   "cats":["Medien","Apps"]}
//   Display -> PC  {"t":"sc_run","id":"k1"}  {"t":"sc_move","id":"k1","d":-1|1}  {"t":"sc_del","id":"k1"}
//                  {"t":"sc_cfg"} (Shortcut-App am PC oeffnen)
//   PC -> Display  {"t":"sc_res","id":"k1","ok":true,"msg":"..."}
// Das Display kennt nur IDs: welche Aktion dahintersteht, entscheidet allein die Liste auf dem PC.
#include "keys_ui.h"
#include <Arduino.h>
#include <vector>
#include "pclink.h"
#include "notify_ui.h"
#include "fonts.h"
#include "icons.h"
#include "theme.h"
#include "board_pins.h"

struct Key { String id, name, cat; uint32_t icon; uint32_t color; bool confirm; };
static std::vector<Key> keys;
static std::vector<String> cats;
static bool haveList = false;
static uint32_t listVer = 0, shownVer = UINT32_MAX;
static String curCat;   // "" = alle

static lv_obj_t *root, *catRow, *grid, *emptyLbl;
static lv_obj_t *sheet = nullptr;   // Bestaetigung / Bearbeiten

static const int CAT_H = 30;
static const int AREA_H = LCD_H - TOP_H - NAV_H;

static String utf8(uint32_t cp) {
  char b[5] = {0};
  if (cp < 0x80) b[0] = cp;
  else if (cp < 0x800) { b[0] = 0xC0 | (cp >> 6); b[1] = 0x80 | (cp & 0x3F); }
  else { b[0] = 0xE0 | (cp >> 12); b[1] = 0x80 | ((cp >> 6) & 0x3F); b[2] = 0x80 | (cp & 0x3F); }
  return String(b);
}

static const Key *findKey(const String &id) {
  for (auto &k : keys) if (k.id == id) return &k;
  return nullptr;
}

// ---------- Empfang ----------
static void onList(JsonObjectConst m) {
  keys.clear();
  cats.clear();
  for (JsonVariantConst c : m["cats"].as<JsonArrayConst>()) cats.push_back(c.as<String>());
  for (JsonObjectConst o : m["items"].as<JsonArrayConst>()) {
    Key k;
    k.id = o["id"] | "";
    k.name = o["n"] | "";
    k.cat = o["cat"] | "";
    k.icon = o["ic"] | 0;
    if (k.icon < 0xE000 || k.icon > 0xF8FF) k.icon = 0;   // nur Symbole aus der eigenen Schrift
    k.color = strtoul(o["c"] | "2A3148", nullptr, 16);
    k.confirm = (o["cf"] | 0) != 0;
    if (k.id.length()) keys.push_back(k);
  }
  bool found = curCat.isEmpty();
  for (auto &c : cats) if (c == curCat) found = true;
  if (!found) curCat = "";
  haveList = true;
  listVer++;
  Serial.printf("Shortcuts: %u vom PC\n", (unsigned)keys.size());
}

static void onResult(JsonObjectConst m) {
  if (m["ok"] | false) return;   // Erfolg sieht man am PC selbst
  const Key *k = findKey(m["id"] | "");
  Notify n;
  n.key = "sc-err";
  n.title = k ? "Shortcut \"" + k->name + "\" fehlgeschlagen" : String("Shortcut fehlgeschlagen");
  n.text = m["msg"] | "";
  n.color = COL_ERR;
  n.icon = ICON_KEYBOARD;
  n.durMs = 6000;
  notify_push(n);
}

static void send(const char *t, const String &id, int d = 0) {
  String j = String("{\"t\":\"") + t + "\",\"id\":\"" + id + "\"";
  if (d) j += String(",\"d\":") + d;
  pclink_send_json(j + "}");
}

// ---------- Bestaetigen / Bearbeiten ----------
static void closeSheet() {
  if (sheet) lv_obj_delete(sheet);
  sheet = nullptr;
}

static lv_obj_t *sheetButton(lv_obj_t *parent, const String &text, lv_color_t bg, int w) {
  lv_obj_t *b = lv_button_create(parent);
  lv_obj_set_size(b, w, 40);
  lv_obj_set_style_radius(b, 20, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_set_style_bg_color(b, bg, 0);
  lv_obj_t *l = lv_label_create(b);
  lv_obj_set_style_text_font(l, F14, 0);
  lv_obj_set_style_text_color(l, COL_TEXT, 0);
  lv_label_set_text(l, tr(text).c_str());
  lv_obj_center(l);
  return b;
}

static lv_obj_t *openSheet(const String &title, const String &text) {
  closeSheet();
  sheet = lv_obj_create(lv_layer_top());
  lv_obj_set_size(sheet, LCD_W, LCD_H);
  lv_obj_set_style_bg_color(sheet, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(sheet, LV_OPA_60, 0);
  lv_obj_set_style_border_width(sheet, 0, 0);
  lv_obj_set_style_radius(sheet, 0, 0);
  lv_obj_remove_flag(sheet, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(sheet, [](lv_event_t *e) {   // Tippen neben die Karte schliesst
    if (lv_event_get_target(e) == sheet) closeSheet();
  }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t *card = lv_obj_create(sheet);
  lv_obj_set_size(card, 360, LV_SIZE_CONTENT);
  lv_obj_center(card);
  lv_obj_set_style_bg_color(card, COL_PANEL, 0);
  lv_obj_set_style_border_width(card, 0, 0);
  lv_obj_set_style_radius(card, 14, 0);
  lv_obj_set_style_pad_all(card, 14, 0);
  lv_obj_set_style_pad_row(card, 10, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_t *t = lv_label_create(card);
  lv_obj_set_style_text_font(t, F18, 0);
  lv_obj_set_style_text_color(t, COL_TEXT, 0);
  lv_label_set_text(t, tr(title).c_str());
  if (text.length()) {
    lv_obj_t *x = lv_label_create(card);
    lv_obj_set_width(x, lv_pct(100));
    lv_obj_set_style_text_font(x, F14, 0);
    lv_obj_set_style_text_color(x, COL_DIM, 0);
    lv_label_set_text(x, tr(text).c_str());
  }
  lv_obj_t *row = lv_obj_create(card);
  lv_obj_set_size(row, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(row, 0, 0);
  lv_obj_set_style_pad_all(row, 0, 0);
  lv_obj_set_style_pad_gap(row, 8, 0);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
  return row;
}

static String sheetId;   // Shortcut, auf den sich das offene Fenster bezieht

static void askConfirm(const Key &k) {
  sheetId = k.id;
  lv_obj_t *row = openSheet(k.name + " ausführen?", "Dieser Shortcut verlangt eine Bestätigung.");
  lv_obj_t *no = sheetButton(row, "Abbrechen", COL_PANEL2, 120);
  lv_obj_add_event_cb(no, [](lv_event_t *) { closeSheet(); }, LV_EVENT_CLICKED, nullptr);
  lv_obj_t *yes = sheetButton(row, "Ausführen", COL_KEYS, 120);
  lv_obj_add_event_cb(yes, [](lv_event_t *) {
    send("sc_run", sheetId);
    closeSheet();
  }, LV_EVENT_CLICKED, nullptr);
}

static void askDelete() {
  const Key *k = findKey(sheetId);
  if (!k) { closeSheet(); return; }
  lv_obj_t *row = openSheet(k->name + " löschen?", "Der Shortcut wird auch aus der Liste auf dem PC entfernt.");
  lv_obj_t *no = sheetButton(row, "Behalten", COL_PANEL2, 120);
  lv_obj_add_event_cb(no, [](lv_event_t *) { closeSheet(); }, LV_EVENT_CLICKED, nullptr);
  lv_obj_t *yes = sheetButton(row, "Löschen", COL_ERR, 120);
  lv_obj_add_event_cb(yes, [](lv_event_t *) {
    send("sc_del", sheetId);
    closeSheet();
  }, LV_EVENT_CLICKED, nullptr);
}

static void openEdit(const Key &k) {
  sheetId = k.id;
  lv_obj_t *row = openSheet(k.name, "Reihenfolge ändern oder löschen. Name, Symbol, Farbe und Aktion stellst du in der Shortcut-App am PC ein.");
  lv_obj_t *l = sheetButton(row, LV_SYMBOL_LEFT " Nach vorn", COL_PANEL2, 104);
  lv_obj_add_event_cb(l, [](lv_event_t *) { send("sc_move", sheetId, -1); closeSheet(); }, LV_EVENT_CLICKED, nullptr);
  lv_obj_t *r = sheetButton(row, "Nach hinten " LV_SYMBOL_RIGHT, COL_PANEL2, 116);
  lv_obj_add_event_cb(r, [](lv_event_t *) { send("sc_move", sheetId, 1); closeSheet(); }, LV_EVENT_CLICKED, nullptr);
  lv_obj_t *d = sheetButton(row, "Löschen", COL_ERR, 96);
  lv_obj_add_event_cb(d, [](lv_event_t *) { askDelete(); }, LV_EVENT_CLICKED, nullptr);
}

// ---------- Aufbau ----------
static void onKey(lv_event_t *e) {
  const Key *k = findKey(*(String *)lv_event_get_user_data(e));
  if (!k) return;
  if (lv_event_get_code(e) == LV_EVENT_LONG_PRESSED) {
    lv_obj_add_state((lv_obj_t *)lv_event_get_target(e), LV_STATE_USER_1);   // folgendes CLICKED ignorieren
    openEdit(*k);
    return;
  }
  lv_obj_t *btn = (lv_obj_t *)lv_event_get_target(e);
  if (lv_obj_has_state(btn, LV_STATE_USER_1)) { lv_obj_remove_state(btn, LV_STATE_USER_1); return; }
  static uint32_t lastAt = 0;
  static String lastId;
  if (lastId == k->id && millis() - lastAt < 400) return;   // Doppeltipp nur einmal
  lastId = k->id;
  lastAt = millis();
  if (k->confirm) askConfirm(*k);
  else send("sc_run", k->id);
}

static std::vector<String *> idStore;   // user_data der Knoepfe (lebt bis zum naechsten Neuaufbau)

static void addKey(const Key &k) {
  lv_color_t c = lv_color_hex(k.color);
  lv_obj_t *b = lv_button_create(grid);
  lv_obj_set_size(b, 112, 70);
  lv_obj_set_style_radius(b, 12, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_set_style_bg_color(b, c, 0);
  lv_obj_set_style_bg_color(b, lv_color_mix(c, lv_color_black(), 160), LV_STATE_PRESSED);
  lv_obj_set_style_pad_all(b, 4, 0);
  lv_obj_t *ic = lv_label_create(b);
  lv_obj_set_style_text_font(ic, F24, 0);
  // helle Knoepfe bekommen dunkle Schrift
  uint32_t lum = ((k.color >> 16) & 0xFF) * 3 + ((k.color >> 8) & 0xFF) * 6 + (k.color & 0xFF);
  lv_color_t fg = lum > 1600 ? COL_BG : COL_TEXT;
  lv_obj_set_style_text_color(ic, fg, 0);
  lv_label_set_text(ic, k.icon ? utf8(k.icon).c_str() : ICON_KEYBOARD);
  lv_obj_align(ic, LV_ALIGN_TOP_MID, 0, 6);
  lv_obj_t *nl = lv_label_create(b);
  lv_obj_set_width(nl, 104);
  lv_obj_set_style_text_font(nl, F14, 0);
  lv_obj_set_style_text_color(nl, fg, 0);
  lv_obj_set_style_text_align(nl, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(nl, LV_LABEL_LONG_MODE_DOTS);
  lv_label_set_text(nl, tr(k.name).c_str());
  lv_obj_align(nl, LV_ALIGN_BOTTOM_MID, 0, -2);
  String *id = new String(k.id);
  idStore.push_back(id);
  lv_obj_add_event_cb(b, onKey, LV_EVENT_CLICKED, id);
  lv_obj_add_event_cb(b, onKey, LV_EVENT_LONG_PRESSED, id);
}

static lv_obj_t *catButton(const String &name, const String &value) {
  lv_obj_t *b = lv_button_create(catRow);
  lv_obj_set_height(b, CAT_H - 4);
  lv_obj_set_width(b, LV_SIZE_CONTENT);
  lv_obj_set_style_pad_hor(b, 12, 0);
  lv_obj_set_style_radius(b, 13, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  bool on = value == curCat;
  lv_obj_set_style_bg_color(b, on ? COL_KEYS : COL_PANEL2, 0);
  lv_obj_t *l = lv_label_create(b);
  lv_obj_set_style_text_font(l, F14, 0);
  lv_obj_set_style_text_color(l, COL_TEXT, 0);
  lv_label_set_text(l, tr(name).c_str());
  lv_obj_center(l);
  String *v = new String(value);
  idStore.push_back(v);
  lv_obj_add_event_cb(b, [](lv_event_t *e) {
    curCat = *(String *)lv_event_get_user_data(e);
    shownVer = UINT32_MAX;
  }, LV_EVENT_CLICKED, v);
  return b;
}

static void rebuild() {
  lv_obj_clean(catRow);
  lv_obj_clean(grid);
  for (auto *p : idStore) delete p;
  idStore.clear();

  bool any = !keys.empty();
  if (cats.size() > 1) {
    lv_obj_remove_flag(catRow, LV_OBJ_FLAG_HIDDEN);
    catButton("Alle", "");
    for (auto &c : cats) catButton(c, c);
    lv_obj_set_pos(grid, 0, CAT_H + 2);
    lv_obj_set_height(grid, AREA_H - CAT_H - 2);
  } else {
    lv_obj_add_flag(catRow, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_pos(grid, 0, 0);
    lv_obj_set_height(grid, AREA_H);
  }
  // Knopf "Shortcut-App am PC oeffnen" (immer zuletzt)
  for (auto &k : keys) if (curCat.isEmpty() || k.cat == curCat) addKey(k);
  lv_obj_t *cfgBtn = lv_button_create(grid);
  lv_obj_set_size(cfgBtn, 112, 70);
  lv_obj_set_style_radius(cfgBtn, 12, 0);
  lv_obj_set_style_shadow_width(cfgBtn, 0, 0);
  lv_obj_set_style_bg_opa(cfgBtn, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(cfgBtn, 2, 0);
  lv_obj_set_style_border_color(cfgBtn, COL_PANEL3, 0);
  lv_obj_t *cl = lv_label_create(cfgBtn);
  lv_obj_set_style_text_font(cl, F14, 0);
  lv_obj_set_style_text_color(cl, COL_DIM, 0);
  lv_obj_set_style_text_align(cl, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(cl, tr(LV_SYMBOL_PLUS "\nAm PC bearbeiten").c_str());
  lv_obj_center(cl);
  lv_obj_add_event_cb(cfgBtn, [](lv_event_t *) { pclink_send_json("{\"t\":\"sc_cfg\"}"); }, LV_EVENT_CLICKED, nullptr);

  if (!haveList) {
    lv_label_set_text(emptyLbl, tr("Shortcuts werden vom PC geladen …").c_str());
    lv_obj_remove_flag(emptyLbl, LV_OBJ_FLAG_HIDDEN);
  } else if (!any) {
    lv_label_set_text(emptyLbl, tr("Noch keine Shortcuts. Tippe auf \"Am PC bearbeiten\" - auf dem PC öffnet sich die Shortcut-App.").c_str());
    lv_obj_remove_flag(emptyLbl, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(emptyLbl, LV_OBJ_FLAG_HIDDEN);
  }
}

void keysui_create(lv_obj_t *parent) {
  root = parent;
  pclink_on("sc", onList);
  pclink_on("sc_res", onResult);

  catRow = lv_obj_create(root);
  lv_obj_set_pos(catRow, 0, 2);
  lv_obj_set_size(catRow, LCD_W, CAT_H);
  lv_obj_set_style_bg_opa(catRow, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(catRow, 0, 0);
  lv_obj_set_style_pad_hor(catRow, 6, 0);
  lv_obj_set_style_pad_ver(catRow, 0, 0);
  lv_obj_set_style_pad_gap(catRow, 6, 0);
  lv_obj_set_flex_flow(catRow, LV_FLEX_FLOW_ROW);
  lv_obj_set_scroll_dir(catRow, LV_DIR_HOR);
  lv_obj_set_scrollbar_mode(catRow, LV_SCROLLBAR_MODE_OFF);

  grid = lv_obj_create(root);
  lv_obj_set_size(grid, LCD_W, AREA_H);
  lv_obj_set_style_bg_opa(grid, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(grid, 0, 0);
  lv_obj_set_style_pad_all(grid, 6, 0);
  lv_obj_set_style_pad_gap(grid, 6, 0);
  lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_scroll_dir(grid, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(grid, LV_SCROLLBAR_MODE_ACTIVE);

  emptyLbl = lv_label_create(root);
  lv_obj_set_width(emptyLbl, LCD_W - 140);
  lv_obj_set_style_text_font(emptyLbl, F14, 0);
  lv_obj_set_style_text_color(emptyLbl, COL_DIM, 0);
  lv_obj_align(emptyLbl, LV_ALIGN_TOP_RIGHT, -8, 30);
}

void keysui_update() {
  if (!pclink_connected()) { if (sheet) closeSheet(); return; }
  if (shownVer == listVer || lv_obj_has_flag(root, LV_OBJ_FLAG_HIDDEN)) return;
  shownVer = listVer;
  rebuild();
}

// ---------- Daten fuer frei gestaltete Seiten: "sc.<id>" -> Name + Symbol ----------
#include "lay/lay_data.h"
void keysui_feed_layout() {
  static std::vector<String> fed;
  static uint32_t fedSig = 0;
  bool conn = pclink_connected();
  uint32_t sig = conn ? 1 : 0;
  for (auto &k : keys) {
    for (char c : k.id) sig = sig * 31 + c;
    for (char c : k.name) sig = sig * 31 + c;
    sig = sig * 31 + k.icon;
  }
  if (sig == fedSig) return;
  fedSig = sig;
  for (auto &id : fed) lay_unset(("sc." + id).c_str());
  fed.clear();
  if (!conn) return;
  for (auto &k : keys) {
    char hex[12];
    snprintf(hex, sizeof hex, "%lx", (unsigned long)k.icon);
    lay_set_text(("sc." + k.id).c_str(), k.name.c_str(), k.icon ? hex : "");
    fed.push_back(k.id);
  }
}
