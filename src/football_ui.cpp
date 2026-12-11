#include "football_ui.h"
#include <Arduino.h>
#include <time.h>
#include <vector>
#include "football.h"
#include "fonts.h"
#include "icons.h"
#include "theme.h"
#include "board_pins.h"

// Tab 0 = "Meine" (angeheftet + Lieblingsteams), Tab 1..n = Ligen
static lv_obj_t *list;
static std::vector<lv_obj_t *> tabBtns;
static int curTab = 0;
static bool tabChanged = true;
static uint32_t lastVersion = UINT32_MAX;
static int lastMinute = -1;
static String lastSig;
static std::vector<String> rowIds;   // Index = user_data der Zeile
static bool forceRedraw = false;

// Detailansicht eines Spiels (Antippen einer Zeile). Anheften geht nur noch ueber den Stern.
static lv_obj_t *root;                // Container der Fussball-Ansicht
static lv_obj_t *detail = nullptr;    // Overlay, nullptr = geschlossen
static String detailId;
static lv_obj_t *dStar, *dMeta, *dHome, *dAway, *dScore, *dStatus;
static String detailSig;

static const char *WD_SHORT[] = {"So.", "Mo.", "Di.", "Mi.", "Do.", "Fr.", "Sa."};
static const char *MON_SHORT[] = {"Jan.", "Feb.", "März", "Apr.", "Mai", "Juni", "Juli", "Aug.", "Sep.", "Okt.", "Nov.", "Dez."};

static uint32_t localYmd(time_t t) {
  struct tm tm;
  localtime_r(&t, &tm);
  return (tm.tm_year + 1900) * 10000 + (tm.tm_mon + 1) * 100 + tm.tm_mday;
}

static String dayLabel(time_t t) {
  time_t now = time(nullptr);
  uint32_t d = localYmd(t);
  if (d == localYmd(now)) return "Heute";
  if (d == localYmd(now + 86400)) return "Morgen";
  if (d == localYmd(now - 86400)) return "Gestern";
  struct tm tm;
  localtime_r(&t, &tm);
  return String(WD_SHORT[tm.tm_wday]) + " " + tm.tm_mday + ". " + MON_SHORT[tm.tm_mon];
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *f, lv_color_t c, const String &text) {
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, c, 0);
  lv_label_set_text(l, tr(text).c_str());
  return l;
}

static void updateTabStyles() {
  for (size_t i = 0; i < tabBtns.size(); i++) {
    bool on = (int)i == curTab;
    lv_obj_set_style_bg_color(tabBtns[i], on ? COL_FB : COL_PANEL2, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(tabBtns[i], 0), on ? lv_color_black() : COL_TEXT, 0);
  }
}

static void onTab(lv_event_t *e) {
  int idx = (int)(intptr_t)lv_event_get_user_data(e);
  if (idx == curTab) return;
  curTab = idx;
  tabChanged = true;
  updateTabStyles();
}

static void openDetail(const String &id);

static void onRow(lv_event_t *e) {
  size_t idx = (size_t)(intptr_t)lv_event_get_user_data(e);
  if (idx < rowIds.size()) openDetail(rowIds[idx]);
}

static void onStar(lv_event_t *e) {
  size_t idx = (size_t)(intptr_t)lv_event_get_user_data(e);
  if (idx >= rowIds.size()) return;
  football_toggle_pin(rowIds[idx]);
  forceRedraw = true;
}

// Stern-Knopf: gross genug fuer den resistiven Touch, gelb = angeheftet
static lv_obj_t *starButton(lv_obj_t *parent, bool pinned, int w, int h) {
  lv_obj_t *b = lv_button_create(parent);
  lv_obj_set_size(b, w, h);
  lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
  lv_obj_set_style_bg_color(b, COL_PANEL3, LV_STATE_PRESSED);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_set_style_radius(b, 6, 0);
  lv_obj_set_style_pad_all(b, 0, 0);
  lv_obj_t *l = label(b, F18, pinned ? COL_PIN : COL_PANEL3, ICON_STAR);
  lv_obj_center(l);
  return b;
}

static void setStar(lv_obj_t *btn, bool pinned) {
  lv_obj_set_style_text_color(lv_obj_get_child(btn, 0), pinned ? COL_PIN : COL_PANEL3, 0);
}

static lv_obj_t *dBody, *dStats, *dEvents;
static uint32_t detailVer = UINT32_MAX;
static int8_t detailHomeSide = 0;

static void closeDetail() {
  if (!detail) return;
  lv_obj_delete(detail);
  detail = nullptr;
  detailId = "";
  football_detail_request("");
  forceRedraw = true;
}

static String scoreText(const Match &m) {
  return m.homeScore < 0 ? String("- : -") : String(m.homeScore) + " : " + String(m.awayScore);   // FNUM hat kein "–"
}

static void updateDetail(const std::vector<Match> &all) {
  if (!detail) return;
  const Match *m = nullptr;
  for (auto &x : all) if (x.id == detailId) { m = &x; break; }
  if (!m) {   // Spiel nicht mehr in den Daten
    if (all.size()) closeDetail();
    return;
  }
  bool pinned = football_is_pinned(m->id);
  String sig = String(m->state) + m->detail + m->homeScore + ':' + m->awayScore + (pinned ? "P" : "") + m->home + m->away;
  if (sig == detailSig) return;
  detailSig = sig;

  setStar(dStar, pinned);
  struct tm tm;
  localtime_r(&m->kickoff, &tm);
  char hm[8];
  snprintf(hm, sizeof(hm), "%02d:%02d", tm.tm_hour, tm.tm_min);
  lv_label_set_text(dMeta, tr(String(LEAGUES[m->league].name) + "  ·  " + dayLabel(m->kickoff) + ", " + hm).c_str());
  lv_label_set_text(dHome, tr(m->home).c_str());
  lv_label_set_text(dAway, tr(m->away).c_str());
  lv_label_set_text(dScore, scoreText(*m).c_str());
  lv_obj_set_style_text_color(dScore, m->state == MS_LIVE ? COL_LIVE : COL_TEXT, 0);
  lv_label_set_text(dStatus, tr(status_text_de(*m)).c_str());
  lv_obj_set_style_text_color(dStatus, m->state == MS_LIVE ? COL_LIVE : COL_DIM, 0);
}

// ---------- Statistik + Ereignisse (aus football_detail_snapshot) ----------
static lv_obj_t *section(lv_obj_t *parent, const char *title) {
  lv_obj_t *c = lv_obj_create(parent);
  lv_obj_set_width(c, lv_pct(100));
  lv_obj_set_height(c, LV_SIZE_CONTENT);
  lv_obj_set_style_bg_color(c, COL_PANEL, 0);
  lv_obj_set_style_border_width(c, 0, 0);
  lv_obj_set_style_radius(c, 10, 0);
  lv_obj_set_style_pad_all(c, 8, 0);
  lv_obj_set_style_pad_row(c, 4, 0);
  lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
  lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
  if (title && *title) label(c, F14, COL_DIM, title);
  return c;
}

static void statRow(lv_obj_t *parent, const MatchStat &st) {
  lv_obj_t *r = lv_obj_create(parent);
  lv_obj_set_size(r, lv_pct(100), 30);
  lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(r, 0, 0);
  lv_obj_set_style_pad_all(r, 0, 0);
  lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(r, LV_OBJ_FLAG_CLICKABLE);
  bool hLead = st.h > st.a, aLead = st.a > st.h;
  lv_obj_t *h = label(r, F14, hLead ? COL_TEXT : COL_DIM, st.home);
  lv_obj_align(h, LV_ALIGN_TOP_LEFT, 0, 0);
  lv_obj_t *n = label(r, F14, COL_DIM, st.label);
  lv_obj_align(n, LV_ALIGN_TOP_MID, 0, 0);
  lv_obj_t *a = label(r, F14, aLead ? COL_TEXT : COL_DIM, st.away);
  lv_obj_align(a, LV_ALIGN_TOP_RIGHT, 0, 0);
  // Balken: Anteil Heim (links, gruen) / Gast (rechts)
  float sum = st.h + st.a;
  const int BW = LCD_W - 8 - 16 - 4;
  int hw = sum > 0 ? (int)(BW * st.h / sum) : BW / 2;
  lv_obj_t *bh = lv_obj_create(r);
  lv_obj_set_size(bh, hw > 0 ? hw : 1, 5);
  lv_obj_align(bh, LV_ALIGN_BOTTOM_LEFT, 0, -2);
  lv_obj_set_style_bg_color(bh, hLead ? COL_FB : COL_PANEL3, 0);
  lv_obj_set_style_border_width(bh, 0, 0);
  lv_obj_set_style_radius(bh, 2, 0);
  lv_obj_t *ba = lv_obj_create(r);
  lv_obj_set_size(ba, BW - hw > 0 ? BW - hw : 1, 5);
  lv_obj_align(ba, LV_ALIGN_BOTTOM_RIGHT, 0, -2);
  lv_obj_set_style_bg_color(ba, aLead ? COL_FB : COL_PANEL3, 0);
  lv_obj_set_style_border_width(ba, 0, 0);
  lv_obj_set_style_radius(ba, 2, 0);
}

static void eventRow(lv_obj_t *parent, const MatchEvent &e) {
  lv_obj_t *r = lv_obj_create(parent);
  lv_obj_set_size(r, lv_pct(100), 22);
  lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(r, 0, 0);
  lv_obj_set_style_pad_all(r, 0, 0);
  lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(r, LV_OBJ_FLAG_CLICKABLE);

  if (e.kind == 'h' || e.kind == 'f') {   // Halbzeit / Abpfiff: mittig
    lv_obj_t *l = label(r, F14, COL_DIM, String(e.kind == 'h' ? "Halbzeit" : "Abpfiff") + "  ·  " + e.minute);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
    return;
  }
  lv_obj_t *mi = label(r, F14, COL_DIM, e.minute);
  lv_obj_set_width(mi, 50);
  lv_obj_set_style_text_align(mi, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(mi, LV_ALIGN_CENTER, 0, 0);

  // Symbol: Ball / Karte / Wechsel
  lv_obj_t *icon;
  if (e.kind == 'y' || e.kind == 'r') {
    icon = lv_obj_create(r);
    lv_obj_set_size(icon, 10, 14);
    lv_obj_set_style_radius(icon, 2, 0);
    lv_obj_set_style_border_width(icon, 0, 0);
    lv_obj_set_style_bg_color(icon, e.kind == 'y' ? lv_color_hex(0xF5C518) : COL_ERR, 0);
  } else {
    icon = label(r, F14, e.kind == 's' ? COL_DIM : COL_FB, e.kind == 's' ? LV_SYMBOL_REFRESH : ICON_FOOTBALL);
  }
  String text = e.who;
  if (e.kind == 'p') text += " (Elfm.)";
  if (e.kind == 'o') text += " (Eigentor)";
  if (e.kind == 's' && e.who2.length()) text = e.who + " für " + e.who2;
  else if ((e.kind == 'g' || e.kind == 'p') && e.who2.length()) text += "  ·  " + e.who2;   // Vorlage
  const int TW = (LCD_W - 8 - 16) / 2 - 25 - 24;
  lv_obj_t *t = label(r, F14, e.kind == 's' ? COL_DIM : COL_TEXT, text);
  lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(t, TW);
  bool home = e.side != 2;
  if (home) {   // Heim links von der Minute, Gast rechts
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(icon, LV_ALIGN_CENTER, -25 - 12, 0);
    lv_obj_align(t, LV_ALIGN_CENTER, -25 - 24 - TW / 2, 0);
  } else {
    lv_obj_align(icon, LV_ALIGN_CENTER, 25 + 12, 0);
    lv_obj_align(t, LV_ALIGN_CENTER, 25 + 24 + TW / 2, 0);
  }
}

static void updateDetailData() {
  if (!detail) return;
  uint32_t v = football_detail_version();
  if (v == detailVer) return;
  detailVer = v;
  MatchDetail d;
  football_detail_snapshot(d);
  if (d.id != detailId) return;
  lv_obj_clean(dStats);
  lv_obj_clean(dEvents);
  label(dStats, F14, COL_DIM, "Statistik");
  label(dEvents, F14, COL_DIM, "Ereignisse");
  if (!d.loaded) {
    label(dStats, F14, COL_DIM, d.error.length() ? "Nicht geladen: " + d.error : String("Wird geladen …"));
    lv_obj_add_flag(dEvents, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  lv_obj_remove_flag(dEvents, LV_OBJ_FLAG_HIDDEN);
  if (d.stats.empty()) label(dStats, F14, COL_DIM, "Noch keine Statistik (vor dem Anpfiff).");
  for (auto &st : d.stats) statRow(dStats, st);
  bool any = false;
  for (auto &e : d.events) {
    if (e.kind == 0) continue;
    eventRow(dEvents, e);
    any = true;
  }
  if (!any) label(dEvents, F14, COL_DIM, "Noch keine Ereignisse.");
}

static void openDetail(const String &id) {
  closeDetail();
  detailId = id;
  detailSig = "";
  detailVer = UINT32_MAX;
  football_detail_request(id);

  detail = lv_obj_create(root);
  lv_obj_set_pos(detail, 0, 0);
  lv_obj_set_size(detail, LCD_W, LCD_H - TOP_H - NAV_H);
  lv_obj_set_style_bg_color(detail, COL_BG, 0);
  lv_obj_set_style_border_width(detail, 0, 0);
  lv_obj_set_style_radius(detail, 0, 0);
  lv_obj_set_style_pad_all(detail, 0, 0);
  lv_obj_remove_flag(detail, LV_OBJ_FLAG_SCROLLABLE);

  // Kopf (fest): Zurueck, Liga/Datum, Stern
  lv_obj_t *back = lv_button_create(detail);
  lv_obj_set_size(back, 96, 30);
  lv_obj_set_pos(back, 4, 3);
  lv_obj_set_style_radius(back, 15, 0);
  lv_obj_set_style_shadow_width(back, 0, 0);
  lv_obj_set_style_bg_color(back, COL_PANEL2, 0);
  lv_obj_t *bl = label(back, F14, COL_TEXT, LV_SYMBOL_LEFT "  Zurück");
  lv_obj_center(bl);
  lv_obj_add_event_cb(back, [](lv_event_t *) { closeDetail(); }, LV_EVENT_CLICKED, nullptr);

  dMeta = label(detail, F14, COL_DIM, "");
  lv_obj_set_width(dMeta, LCD_W - 110 - 56);
  lv_label_set_long_mode(dMeta, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_style_text_align(dMeta, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(dMeta, LV_ALIGN_TOP_MID, 0, 10);

  dStar = starButton(detail, football_is_pinned(id), 48, 36);
  lv_obj_align(dStar, LV_ALIGN_TOP_RIGHT, -4, 0);
  lv_obj_add_event_cb(dStar, [](lv_event_t *) {
    football_toggle_pin(detailId);
    setStar(dStar, football_is_pinned(detailId));
    detailSig = "";
    forceRedraw = true;
  }, LV_EVENT_CLICKED, nullptr);

  // Inhalt (scrollbar): Spielstand, Statistik, Ereignisse
  dBody = lv_obj_create(detail);
  lv_obj_set_pos(dBody, 0, 38);
  lv_obj_set_size(dBody, LCD_W, LCD_H - TOP_H - NAV_H - 38);
  lv_obj_set_style_bg_opa(dBody, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(dBody, 0, 0);
  lv_obj_set_style_radius(dBody, 0, 0);
  lv_obj_set_style_pad_hor(dBody, 4, 0);
  lv_obj_set_style_pad_ver(dBody, 2, 0);
  lv_obj_set_style_pad_row(dBody, 6, 0);
  lv_obj_set_flex_flow(dBody, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_scroll_dir(dBody, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(dBody, LV_SCROLLBAR_MODE_ACTIVE);

  lv_obj_t *card = lv_obj_create(dBody);
  lv_obj_set_size(card, lv_pct(100), 92);
  lv_obj_set_style_bg_color(card, COL_PANEL, 0);
  lv_obj_set_style_border_width(card, 0, 0);
  lv_obj_set_style_radius(card, 10, 0);
  lv_obj_set_style_pad_all(card, 0, 0);
  lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(card, LV_OBJ_FLAG_CLICKABLE);

  const int NAME_W = 165;
  dHome = label(card, F18, COL_TEXT, "");
  lv_obj_set_width(dHome, NAME_W);
  lv_label_set_long_mode(dHome, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_style_text_align(dHome, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(dHome, LV_ALIGN_LEFT_MID, 6, -6);

  dAway = label(card, F18, COL_TEXT, "");
  lv_obj_set_width(dAway, NAME_W);
  lv_label_set_long_mode(dAway, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_style_text_align(dAway, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(dAway, LV_ALIGN_RIGHT_MID, -6, -6);

  dScore = label(card, FNUM, COL_TEXT, "");
  lv_obj_align(dScore, LV_ALIGN_CENTER, 0, -10);

  dStatus = label(card, F14, COL_DIM, "");
  lv_obj_align(dStatus, LV_ALIGN_CENTER, 0, 24);

  dStats = section(dBody, "");
  dEvents = section(dBody, "");

  forceRedraw = true;   // fbui_update fuellt die Werte
}

void fbui_open_match(const String &id) { openDetail(id); }

void fbui_create(lv_obj_t *parent) {
  root = parent;
  // Tab-Leiste
  const int TAB_W = 64, TAB_H = 26;
  for (int i = 0; i <= LEAGUE_COUNT; i++) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, TAB_W, TAB_H);
    lv_obj_set_pos(b, 4 + i * (TAB_W + 4), 3);
    lv_obj_set_style_radius(b, 13, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_t *l = label(b, F14, COL_TEXT, i == 0 ? String(ICON_STAR " Meine") : String(LEAGUES[i - 1].tag));
    lv_obj_center(l);
    lv_obj_add_event_cb(b, onTab, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    tabBtns.push_back(b);
  }
  updateTabStyles();

  // Spielliste
  list = lv_obj_create(parent);
  lv_obj_set_pos(list, 0, 32);
  lv_obj_set_size(list, LCD_W, LCD_H - TOP_H - NAV_H - 32);
  lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(list, 0, 0);
  lv_obj_set_style_radius(list, 0, 0);
  lv_obj_set_style_pad_hor(list, 4, 0);
  lv_obj_set_style_pad_ver(list, 2, 0);
  lv_obj_set_style_pad_row(list, 3, 0);
  lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_scroll_dir(list, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_ACTIVE);
}

static lv_obj_t *addRow(const Match &m, bool big) {
  const int STAR_W = 44;
  bool pinned = football_is_pinned(m.id);
  bool fav = football_is_favorite(m.homeId) || football_is_favorite(m.awayId);
  const int H = big ? 48 : 36;

  lv_obj_t *row = lv_obj_create(list);
  lv_obj_set_size(row, lv_pct(100), H);
  lv_obj_set_style_bg_color(row, pinned ? COL_PANEL2 : COL_PANEL, 0);
  lv_obj_set_style_bg_color(row, COL_PANEL3, LV_STATE_PRESSED);
  lv_obj_set_style_radius(row, 6, 0);
  lv_obj_set_style_border_width(row, pinned ? 1 : 0, 0);
  lv_obj_set_style_border_color(row, COL_PIN, 0);
  lv_obj_set_style_pad_all(row, 0, 0);
  lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
  rowIds.push_back(m.id);
  lv_obj_add_event_cb(row, onRow, LV_EVENT_CLICKED, (void *)(intptr_t)(rowIds.size() - 1));

  // Status / Anstoss
  lv_color_t stCol = m.state == MS_LIVE ? COL_LIVE : m.state == MS_POST ? COL_DIM : COL_TEXT;
  lv_obj_t *st = label(row, F14, stCol, status_text_de(m));
  lv_obj_set_width(st, 54);
  lv_obj_set_style_text_align(st, LV_TEXT_ALIGN_CENTER, 0);
  if (big) {
    lv_obj_align(st, LV_ALIGN_LEFT_MID, 4, -8);
    lv_obj_t *tag = label(row, F14, COL_DIM, LEAGUES[m.league].tag);
    lv_obj_set_width(tag, 54);
    lv_obj_set_style_text_align(tag, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(tag, LV_ALIGN_LEFT_MID, 4, 10);
  } else {
    lv_obj_align(st, LV_ALIGN_LEFT_MID, 4, 0);
  }

  const lv_font_t *nf = big ? F18 : F14;
  const int NAME_W = 140;
  lv_obj_t *h = label(row, nf, COL_TEXT, m.home);
  lv_label_set_long_mode(h, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(h, NAME_W);
  lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_align(h, LV_ALIGN_LEFT_MID, 60, 0);

  String score = m.homeScore < 0 ? String("–") : String(m.homeScore) + " : " + String(m.awayScore);
  lv_obj_t *sc = label(row, big ? F24 : F18, m.state == MS_LIVE ? COL_LIVE : COL_TEXT, score);
  lv_obj_set_width(sc, 56);
  lv_obj_set_style_text_align(sc, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(sc, LV_ALIGN_LEFT_MID, 212, 0);

  lv_obj_t *a = label(row, nf, COL_TEXT, m.away);
  lv_label_set_long_mode(a, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(a, NAME_W);
  lv_obj_align(a, LV_ALIGN_LEFT_MID, 270, 0);

  if (fav) {   // Lieblingsteam (Einstellungsseite)
    lv_obj_t *mk = label(row, F14, COL_FB, ICON_HEART);
    lv_obj_align(mk, LV_ALIGN_RIGHT_MID, -STAR_W - 2, 0);
  }
  lv_obj_t *star = starButton(row, pinned, STAR_W, H);
  lv_obj_align(star, LV_ALIGN_RIGHT_MID, 0, 0);
  lv_obj_add_event_cb(star, onStar, LV_EVENT_CLICKED, (void *)(intptr_t)(rowIds.size() - 1));
  return row;
}

static lv_obj_t *addHeader(const String &text) {
  lv_obj_t *l = label(list, F14, COL_DIM, text);
  lv_obj_set_style_pad_top(l, 4, 0);
  return l;
}

static void addInfo(const String &text) {
  lv_obj_t *l = label(list, F14, COL_DIM, text);
  lv_obj_set_width(l, lv_pct(100));
  lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_pad_ver(l, 10, 0);
}

void fbui_update() {
  updateDetailData();   // Statistik/Ereignisse der offenen Match-Ansicht (eigene Version)
  time_t now = time(nullptr);
  struct tm tm;
  localtime_r(&now, &tm);
  uint32_t ver = football_version();
  if (ver == lastVersion && !tabChanged && !forceRedraw && tm.tm_min == lastMinute) return;
  lastVersion = ver;
  lastMinute = tm.tm_min;

  std::vector<Match> all;
  String status;
  football_snapshot(all, status);
  updateDetail(all);

  // sichtbare Spiele waehlen
  time_t dayStart = now - (tm.tm_hour * 3600 + tm.tm_min * 60 + tm.tm_sec) - 86400;   // Beginn von gestern
  std::vector<const Match *> vis;
  for (auto &m : all) {
    if (m.kickoff < dayStart) continue;
    if (curTab == 0) {
      if (football_is_pinned(m.id) || football_is_favorite(m.homeId) || football_is_favorite(m.awayId)) vis.push_back(&m);
    } else if (m.league == curTab - 1) {
      vis.push_back(&m);
    }
  }

  // nur neu zeichnen, wenn sich etwas Sichtbares geaendert hat
  String sig = String(curTab) + '|' + localYmd(now) + '|' + status;
  for (auto *m : vis) {
    sig += m->id + m->state + m->detail + m->homeScore + ':' + m->awayScore +
           (football_is_pinned(m->id) ? "P" : "") + ';';
  }
  if (sig == lastSig && !tabChanged) { forceRedraw = false; return; }
  lastSig = sig;
  forceRedraw = false;

  int32_t keepScroll = tabChanged ? -1 : lv_obj_get_scroll_y(list);
  lv_obj_clean(list);
  rowIds.clear();

  bool big = curTab == 0;
  lv_obj_t *anchor = nullptr;   // hierhin scrollen: erster Tag mit offenen/aktuellen Spielen
  uint32_t lastDay = 0;
  uint32_t today = localYmd(now);
  for (auto *m : vis) {
    uint32_t d = localYmd(m->kickoff);
    lv_obj_t *hdr = nullptr;
    if (d != lastDay) {
      lastDay = d;
      hdr = addHeader(dayLabel(m->kickoff));
    }
    lv_obj_t *row = addRow(*m, big);
    if (!anchor && (m->state == MS_LIVE || d >= today)) anchor = hdr ? hdr : row;
  }

  if (vis.empty()) {
    if (curTab == 0) {
      addInfo("Noch keine Spiele angeheftet.\n\nTippe in einer Liga auf den Stern " ICON_STAR " eines Spiels, um es hier anzuheften – "
              "oder wähle Lieblingsteams auf der Einstellungsseite (http://sportdesk.local).");
    } else {
      addInfo(all.empty() ? "Spiele werden geladen …" : "Keine Spiele von gestern bis in 6 Tagen.");
    }
  }
  lv_obj_t *st = label(list, F14, COL_DIM, status);
  lv_obj_set_width(st, lv_pct(100));
  lv_obj_set_style_text_align(st, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_pad_ver(st, 6, 0);

  lv_obj_update_layout(list);
  if (keepScroll >= 0) lv_obj_scroll_to_y(list, keepScroll, LV_ANIM_OFF);
  else if (anchor) lv_obj_scroll_to_y(list, lv_obj_get_y(anchor) - 2, LV_ANIM_OFF);
  tabChanged = false;
}
