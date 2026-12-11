#include "motogp_ui.h"
#include <Arduino.h>
#include <time.h>
#include "motogp.h"
#include "fonts.h"
#include "icons.h"
#include "theme.h"
#include "board_pins.h"

enum { TAB_NEXT, TAB_RACE, TAB_SPRINT, TAB_QUALI, TAB_STAND, TAB_CAL, TAB_COUNT };
static const char *TAB_NAMES[TAB_COUNT] = {"Nächster", "Rennen", "Sprint", "Quali", "WM", "Kalender"};

static const int BODY_Y = 32;
static const int BODY_H = LCD_H - TOP_H - NAV_H - BODY_Y;

static lv_obj_t *body;
static lv_obj_t *tabBtns[TAB_COUNT];
static lv_obj_t *tabLbl0;   // Beschriftung "Naechster" / "LIVE"
static int curTab = TAB_NEXT;
static bool tabChanged = true;
static uint32_t lastVersion = UINT32_MAX;
static int lastMinute = -1;
static GpData gd;

// Countdown (nur Tab "Naechster")
static lv_obj_t *cdNum[4] = {nullptr};
static lv_obj_t *cdCaption = nullptr;
static time_t cdTarget = 0;
static time_t cdLastShown = 0;

static const char *WD2[] = {"So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"};
static const char *MON[] = {"Jan.", "Feb.", "März", "April", "Mai", "Juni", "Juli", "Aug.", "Sep.", "Okt.", "Nov.", "Dez."};

#define COL_SILVER lv_color_hex(0xC4CCDA)
#define COL_BRONZE lv_color_hex(0xD8904E)

// ---------- Helfer ----------
static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *f, lv_color_t c, const String &text) {
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, c, 0);
  lv_label_set_text(l, tr(text).c_str());
  return l;
}

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, lv_color_t bg) {
  lv_obj_t *b = lv_obj_create(parent);
  lv_obj_set_pos(b, x, y);
  lv_obj_set_size(b, w, h);
  lv_obj_set_style_bg_color(b, bg, 0);
  lv_obj_set_style_border_width(b, 0, 0);
  lv_obj_set_style_radius(b, 8, 0);
  lv_obj_set_style_pad_all(b, 0, 0);
  lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
  return b;
}

static struct tm local(time_t t) {
  struct tm tm;
  localtime_r(&t, &tm);
  return tm;
}

static String hhmm(time_t t) {
  struct tm tm = local(t);
  char b[8];
  snprintf(b, sizeof(b), "%02d:%02d", tm.tm_hour, tm.tm_min);
  return b;
}

// "5.–7. März 2027" / "30. Okt. – 1. Nov. 2026"
static String dateRange(time_t a, time_t b, bool withYear = true) {
  struct tm ta = local(a), tb = local(b);
  String s;
  if (ta.tm_mon == tb.tm_mon) s = String(ta.tm_mday) + ".–" + tb.tm_mday + ". " + MON[tb.tm_mon];
  else s = String(ta.tm_mday) + ". " + MON[ta.tm_mon] + " – " + tb.tm_mday + ". " + MON[tb.tm_mon];
  if (withYear) s += " " + String(tb.tm_year + 1900);
  return s;
}

// naechster GP, der noch nicht vorbei ist
static const GpEvent *nextEvent(time_t now) {
  for (auto &e : gd.calendar)
    if (!e.finished && e.end > now) return &e;
  return nullptr;
}

static void updateTabStyles() {
  for (int i = 0; i < TAB_COUNT; i++) {
    bool on = i == curTab;
    lv_obj_set_style_bg_color(tabBtns[i], on ? COL_GP : COL_PANEL2, 0);
  }
  bool live = gd.live.active;
  lv_label_set_text(tabLbl0, live ? "LIVE" : tr(TAB_NAMES[0]).c_str());
  lv_obj_set_style_text_color(tabLbl0, live && curTab != TAB_NEXT ? COL_LIVE : COL_TEXT, 0);
  if (live) {
    lv_obj_set_style_border_width(tabBtns[0], 1, 0);
    lv_obj_set_style_border_color(tabBtns[0], COL_LIVE, 0);
  } else {
    lv_obj_set_style_border_width(tabBtns[0], 0, 0);
  }
}

static void onTab(lv_event_t *e) {
  int idx = (int)(intptr_t)lv_event_get_user_data(e);
  if (idx == curTab) return;
  curTab = idx;
  tabChanged = true;
  updateTabStyles();
}

void gpui_create(lv_obj_t *parent) {
  const int TAB_W = 74, TAB_H = 26;
  for (int i = 0; i < TAB_COUNT; i++) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, TAB_W, TAB_H);
    lv_obj_set_pos(b, 4 + i * (TAB_W + 5), 3);
    lv_obj_set_style_radius(b, 13, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_t *l = label(b, F14, COL_TEXT, TAB_NAMES[i]);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, onTab, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    tabBtns[i] = b;
    if (i == 0) tabLbl0 = l;
  }
  updateTabStyles();

  body = lv_obj_create(parent);
  lv_obj_set_pos(body, 0, BODY_Y);
  lv_obj_set_size(body, LCD_W, BODY_H);
  lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(body, 0, 0);
  lv_obj_set_style_radius(body, 0, 0);
  lv_obj_set_style_pad_all(body, 0, 0);
}

// ---------- Tab "Naechster GP" ----------
static void updateCountdown(time_t now) {
  if (!cdNum[0] || now == cdLastShown) return;
  cdLastShown = now;
  long d = cdTarget > now ? (long)(cdTarget - now) : 0;
  long v[4] = {d / 86400, (d / 3600) % 24, (d / 60) % 60, d % 60};
  for (int i = 0; i < 4; i++) {
    char b[8];
    snprintf(b, sizeof(b), i == 0 ? "%ld" : "%02ld", v[i]);
    lv_obj_set_style_text_font(cdNum[i], strlen(b) > 2 ? F24 : FNUM, 0);   // 3-stellige Tage passen nur klein
    lv_obj_align(cdNum[i], LV_ALIGN_TOP_MID, 0, strlen(b) > 2 ? 6 : 1);
    lv_label_set_text(cdNum[i], b);
  }
}

static void buildNext(time_t now) {
  lv_obj_remove_flag(body, LV_OBJ_FLAG_SCROLLABLE);
  const GpEvent *ev = nextEvent(now);
  if (!ev) {
    lv_obj_t *l = label(body, F14, COL_DIM, gd.calendar.empty() ? gd.status : String("Keine weiteren Rennen im Kalender."));
    lv_obj_set_width(l, LCD_W - 40);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
    return;
  }

  // ---- links: GP-Infos + Countdown ----
  const int LX = 8, LW = 228;
  int rounds = 0;
  for (auto &e : gd.calendar) if (e.season == ev->season) rounds++;
  label(body, F14, COL_DIM, "Runde " + String(ev->round) + " von " + rounds + "  |  Saison " + ev->season);
  lv_obj_set_pos(lv_obj_get_child(body, -1), LX, 0);

  lv_obj_t *t = label(body, F24, COL_TEXT, ev->title);
  lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(t, LW);
  lv_obj_set_pos(t, LX, 17);

  lv_obj_t *c = label(body, F14, COL_DIM, ev->circuit);
  lv_label_set_long_mode(c, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(c, LW);
  lv_obj_set_pos(c, LX, 46);

  lv_obj_t *dt = label(body, F14, COL_TEXT, String(ICON_CALENDAR " ") + dateRange(ev->start, ev->end));
  lv_obj_set_pos(dt, LX, 64);

  // Ziel des Countdowns: naechste Session, laufende Session oder Wochenend-Beginn
  String caption;
  bool live = false;
  cdTarget = ev->start;
  caption = "bis zum GP-Wochenende";
  for (auto &s : ev->sessions) {
    if (s.end <= now) continue;
    if (s.start <= now) {
      live = true;
      cdTarget = s.end;
      caption = "LIVE: " + gp_session_name_de(s.code) + " – noch";
    } else {
      cdTarget = s.start;
      struct tm tm = local(s.start);
      caption = "bis " + gp_session_name_de(s.code) + "  (" + WD2[tm.tm_wday] + " " + hhmm(s.start) + ")";
    }
    break;
  }
  cdCaption = label(body, F14, live ? COL_LIVE : COL_DIM, caption);
  lv_obj_set_pos(cdCaption, LX, 86);

  static const char *UNITS[4] = {"Tage", "Std", "Min", "Sek"};
  const int BW = 53, BH = 54, BY = 106;
  for (int i = 0; i < 4; i++) {
    lv_obj_t *b = box(body, LX + i * (BW + 5), BY, BW, BH, COL_PANEL);
    if (live) {
      lv_obj_set_style_border_width(b, 1, 0);
      lv_obj_set_style_border_color(b, COL_LIVE, 0);
    }
    cdNum[i] = label(b, FNUM, i == 0 ? COL_GP : COL_TEXT, "--");
    lv_obj_align(cdNum[i], LV_ALIGN_TOP_MID, 0, 1);
    lv_obj_t *u = label(b, F14, COL_DIM, UNITS[i]);
    lv_obj_align(u, LV_ALIGN_BOTTOM_MID, 0, -3);
  }
  cdLastShown = 0;
  updateCountdown(now);

  // ---- rechts: Zeitplan ----
  const int RX = 246, RW = LCD_W - RX - 6;
  lv_obj_t *panel = box(body, RX, 0, RW, BODY_H - 4, COL_PANEL);
  lv_obj_t *h = label(panel, F14, COL_DIM, String(ICON_CLOCK " Zeitplan (deine Zeit)"));
  lv_obj_set_pos(h, 8, 4);

  if (ev->sessions.empty()) {
    lv_obj_t *l = label(panel, F14, COL_DIM,
                        "Die genauen Startzeiten werden meist kurz vor dem Rennwochenende veröffentlicht.");
    lv_obj_set_width(l, RW - 16);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(l, 8, 28);
    // danach folgender GP als Vorschau
    const GpEvent *after = nullptr;
    for (auto &e : gd.calendar) if (e.start > ev->start) { after = &e; break; }
    if (after) {
      lv_obj_t *a = label(panel, F14, COL_TEXT, "Danach: " + after->title + "\n" + dateRange(after->start, after->end, false));
      lv_obj_set_width(a, RW - 16);
      lv_obj_set_pos(a, 8, 100);
    }
    return;
  }

  int y = 24;
  const int ROW_H = (BODY_H - 4 - y - 4) / max<int>(8, ev->sessions.size());
  bool nextMarked = false;
  for (auto &s : ev->sessions) {
    bool past = s.end <= now;
    bool running = s.start <= now && s.end > now;
    bool isNext = !past && !running && !nextMarked;
    if (isNext) nextMarked = true;
    lv_color_t col = running ? COL_LIVE : past ? COL_DIM : isNext ? COL_PIN : COL_TEXT;
    struct tm tm = local(s.start);
    bool big = s.code == "RAC" || s.code == "SPR";
    lv_obj_t *d = label(panel, F14, col, String(WD2[tm.tm_wday]) + "  " + hhmm(s.start));
    lv_obj_set_pos(d, 8, y);
    lv_obj_t *n = label(panel, F14, col, gp_session_name_de(s.code) + (running ? "  LIVE" : ""));
    lv_obj_set_pos(n, 92, y);
    if (big && !past && !running) lv_obj_set_style_text_color(n, isNext ? COL_PIN : COL_GP, 0);
    y += ROW_H;
  }
}

// ---------- Live-Timing (ersetzt "Naechster" waehrend einer Session) ----------
static void buildLive(time_t now) {
  const GpLive &lv = gd.live;
  lv_obj_add_flag(body, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(body, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_ACTIVE);
  lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_hor(body, 4, 0);
  lv_obj_set_style_pad_row(body, 2, 0);

  String head = (lv.finished ? String("Beendet  |  ") : String("LIVE  |  ")) + lv.title + "  |  " + lv.session;
  if (lv.laps && lv.lap) head += "  |  Runde " + String(lv.lap) + "/" + lv.laps;
  else if (!lv.finished && lv.sessEnd > now) head += "  |  noch " + String((lv.sessEnd - now + 59) / 60) + " min";
  if (lv.test) head += "  (Test)";
  lv_obj_t *hl = label(body, F14, lv.finished ? COL_DIM : COL_LIVE, head);
  lv_label_set_long_mode(hl, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(hl, lv_pct(100));
  lv_obj_set_style_pad_ver(hl, 2, 0);

  if (lv.rows.empty()) {
    lv_obj_t *l = label(body, F14, COL_DIM, "Warte auf Zeiten der MotoGP-Klasse …");
    lv_obj_set_width(l, lv_pct(100));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_ver(l, 20, 0);
    return;
  }
  for (auto &r : lv.rows) {
    lv_obj_t *row = lv_obj_create(body);
    lv_obj_set_size(row, lv_pct(100), 22);
    lv_obj_set_style_bg_color(row, r.pos >= 1 && r.pos <= 3 ? COL_PANEL2 : COL_PANEL, 0);
    lv_obj_set_style_radius(row, 4, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);

    lv_color_t pc = r.pos == 1 ? COL_PIN : r.pos == 2 ? COL_SILVER : r.pos == 3 ? COL_BRONZE : COL_TEXT;
    lv_obj_t *p = label(row, F14, pc, r.pos > 0 ? String(r.pos) : String("–"));
    lv_obj_set_width(p, 24);
    lv_obj_set_style_text_align(p, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(p, LV_ALIGN_LEFT_MID, 2, 0);

    lv_obj_t *stripe = lv_obj_create(row);   // Teamfarbe
    lv_obj_set_size(stripe, 4, 14);
    lv_obj_set_style_bg_color(stripe, lv_color_hex(r.color), 0);
    lv_obj_set_style_border_width(stripe, 0, 0);
    lv_obj_set_style_radius(stripe, 2, 0);
    lv_obj_align(stripe, LV_ALIGN_LEFT_MID, 32, 0);

    lv_obj_t *n = label(row, F14, COL_DIM, String(r.number));
    lv_obj_set_width(n, 24);
    lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(n, LV_ALIGN_LEFT_MID, 38, 0);

    lv_obj_t *nm = label(row, F14, COL_TEXT, r.rider);
    lv_label_set_long_mode(nm, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(nm, 150);
    lv_obj_align(nm, LV_ALIGN_LEFT_MID, 70, 0);

    lv_obj_t *bk = label(row, F14, COL_DIM, r.bike);
    lv_label_set_long_mode(bk, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(bk, 70);
    lv_obj_align(bk, LV_ALIGN_LEFT_MID, 224, 0);

    if (r.pit) {
      lv_obj_t *pit = label(row, F14, COL_WARN, "BOX");
      lv_obj_align(pit, LV_ALIGN_LEFT_MID, 298, 0);
    }
    lv_obj_t *v = label(row, F14, r.pos > 0 ? COL_TEXT : COL_DIM, r.value);
    lv_obj_set_width(v, 120);
    lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(v, LV_ALIGN_RIGHT_MID, -6, 0);
  }
  struct tm tm = local(lv.updated);
  char b[40];
  snprintf(b, sizeof(b), "Zeitnahme %02d:%02d:%02d", tm.tm_hour, tm.tm_min, tm.tm_sec);
  lv_obj_t *st = label(body, F14, COL_DIM, b);
  lv_obj_set_width(st, lv_pct(100));
  lv_obj_set_style_text_align(st, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_pad_ver(st, 6, 0);
}

// ---------- Tabellen (Rennen, Sprint, Quali, WM) ----------
static void buildTable(GpTable t) {
  lv_obj_add_flag(body, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(body, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_ACTIVE);
  lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_hor(body, 4, 0);
  lv_obj_set_style_pad_row(body, 2, 0);

  static const char *NAMES[] = {"Rennen", "Sprint", "Startaufstellung (Quali)", "Fahrer-WM"};
  String head = t == GT_STAND ? String(ICON_TROPHY " WM-Stand ") + gd.standYear + "  |  Fahrer"
                              : String(ICON_FLAG " ") + gd.resultTitle + "  |  " + NAMES[t];
  const std::vector<GpRow> &rows = gd.tables[t];
  lv_obj_t *hl = label(body, F14, COL_DIM, rows.empty() && gd.resultTitle.isEmpty() ? String("") : head);
  lv_obj_set_style_pad_ver(hl, 2, 0);

  if (rows.empty()) {
    lv_obj_t *l = label(body, F14, COL_DIM, gd.resultTitle.isEmpty() && gd.standYear == 0 ? gd.status
                                            : String("Für diese Session gibt es keine Ergebnisse."));
    lv_obj_set_width(l, lv_pct(100));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_ver(l, 20, 0);
    return;
  }

  bool showPts = t != GT_QUALI;
  for (auto &r : rows) {
    lv_obj_t *row = lv_obj_create(body);
    lv_obj_set_size(row, lv_pct(100), 24);
    lv_obj_set_style_bg_color(row, r.pos >= 1 && r.pos <= 3 ? COL_PANEL2 : COL_PANEL, 0);
    lv_obj_set_style_radius(row, 5, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);

    lv_color_t pc = r.pos == 1 ? COL_PIN : r.pos == 2 ? COL_SILVER : r.pos == 3 ? COL_BRONZE : COL_TEXT;
    lv_obj_t *p = label(row, F14, pc, r.pos > 0 ? String(r.pos) + "." : String("–"));
    lv_obj_set_width(p, 28);
    lv_obj_set_style_text_align(p, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(p, LV_ALIGN_LEFT_MID, 2, 0);

    lv_obj_t *n = label(row, F14, COL_DIM, r.number ? String(r.number) : String(""));
    lv_obj_set_width(n, 28);
    lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(n, LV_ALIGN_LEFT_MID, 32, 0);

    lv_obj_t *nm = label(row, F14, r.pos < 0 ? COL_DIM : COL_TEXT, r.rider);
    lv_label_set_long_mode(nm, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(nm, 168);
    lv_obj_align(nm, LV_ALIGN_LEFT_MID, 68, 0);

    lv_obj_t *tm = label(row, F14, COL_DIM, r.team);
    lv_label_set_long_mode(tm, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(tm, 74);
    lv_obj_align(tm, LV_ALIGN_LEFT_MID, 240, 0);

    lv_obj_t *v = label(row, F14, r.pos < 0 ? COL_ERR : COL_TEXT, r.value);
    lv_obj_set_width(v, showPts ? 92 : 140);
    lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(v, LV_ALIGN_LEFT_MID, 316, 0);

    if (showPts && r.points >= 0) {
      lv_obj_t *pt = label(row, F14, t == GT_STAND ? COL_PIN : COL_LIVE, String(r.points));
      lv_obj_set_width(pt, 46);
      lv_obj_set_style_text_align(pt, LV_TEXT_ALIGN_RIGHT, 0);
      lv_obj_align(pt, LV_ALIGN_RIGHT_MID, -6, 0);
    }
  }
  lv_obj_t *st = label(body, F14, COL_DIM, gd.status);
  lv_obj_set_width(st, lv_pct(100));
  lv_obj_set_style_text_align(st, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_pad_ver(st, 6, 0);
}

// ---------- Kalender ----------
static lv_obj_t *buildCalendar(time_t now) {
  lv_obj_add_flag(body, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(body, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_ACTIVE);
  lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_hor(body, 4, 0);
  lv_obj_set_style_pad_row(body, 3, 0);

  if (gd.calendar.empty()) {
    lv_obj_t *l = label(body, F14, COL_DIM, gd.status);
    lv_obj_set_width(l, lv_pct(100));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_ver(l, 20, 0);
    return nullptr;
  }
  const GpEvent *nx = nextEvent(now);
  lv_obj_t *anchor = nullptr;
  int lastSeason = 0;
  for (auto &e : gd.calendar) {
    if (e.season != lastSeason) {
      lastSeason = e.season;
      lv_obj_t *h = label(body, F14, COL_DIM, "Saison " + String(e.season));
      lv_obj_set_style_pad_top(h, 2, 0);
    }
    bool isNext = &e == nx;
    bool done = e.finished || e.end <= now;
    lv_obj_t *row = lv_obj_create(body);
    lv_obj_set_size(row, lv_pct(100), 30);
    lv_obj_set_style_bg_color(row, isNext ? COL_PANEL2 : COL_PANEL, 0);
    lv_obj_set_style_radius(row, 6, 0);
    lv_obj_set_style_border_width(row, isNext ? 1 : 0, 0);
    lv_obj_set_style_border_color(row, COL_GP, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_color_t col = done ? COL_DIM : COL_TEXT;

    lv_obj_t *r = label(row, F14, isNext ? COL_GP : COL_DIM, "R" + String(e.round));
    lv_obj_align(r, LV_ALIGN_LEFT_MID, 8, 0);
    lv_obj_t *d = label(row, F14, col, dateRange(e.start, e.end, false));
    lv_obj_align(d, LV_ALIGN_LEFT_MID, 44, 0);
    lv_obj_t *t = label(row, F14, col, e.title);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(t, 150);
    lv_obj_align(t, LV_ALIGN_LEFT_MID, 160, 0);
    lv_obj_t *c = label(row, F14, COL_DIM, done ? String(LV_SYMBOL_OK) : e.circuit);
    lv_label_set_long_mode(c, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(c, 150);
    lv_obj_set_style_text_align(c, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(c, LV_ALIGN_RIGHT_MID, -8, 0);
    if (isNext) anchor = row;
  }
  return anchor;
}

// ---------- Aktualisierung ----------
void gpui_update() {
  time_t now = time(nullptr);
  struct tm tm = local(now);
  uint32_t ver = motogp_version();
  bool rebuild = tabChanged || ver != lastVersion ||
                 (tm.tm_min != lastMinute && (curTab == TAB_NEXT || curTab == TAB_CAL));
  if (!rebuild) {
    if (curTab == TAB_NEXT) {
      updateCountdown(now);
      if (cdTarget && now >= cdTarget) lastMinute = -1;   // Ziel erreicht -> beim naechsten Aufruf neu aufbauen
    }
    return;
  }
  lastVersion = ver;
  lastMinute = tm.tm_min;
  bool wasLive = gd.live.active;
  motogp_snapshot(gd);
  if (gd.live.active != wasLive) {
    if (gd.live.active && curTab == TAB_NEXT) tabChanged = true;   // Live-Ansicht von oben zeigen
    updateTabStyles();
  }

  int32_t keepScroll = tabChanged ? -1 : lv_obj_get_scroll_y(body);
  lv_obj_clean(body);
  lv_obj_set_flex_flow(body, LV_FLEX_FLOW_ROW);   // zuruecksetzen
  lv_obj_set_layout(body, LV_LAYOUT_NONE);
  lv_obj_set_style_pad_all(body, 0, 0);
  lv_obj_scroll_to_y(body, 0, LV_ANIM_OFF);
  for (auto &n : cdNum) n = nullptr;
  cdCaption = nullptr;

  lv_obj_t *anchor = nullptr;
  switch (curTab) {
    case TAB_NEXT: if (gd.live.active) buildLive(now); else buildNext(now); break;
    case TAB_RACE: buildTable(GT_RACE); break;
    case TAB_SPRINT: buildTable(GT_SPRINT); break;
    case TAB_QUALI: buildTable(GT_QUALI); break;
    case TAB_STAND: buildTable(GT_STAND); break;
    case TAB_CAL: anchor = buildCalendar(now); break;
  }
  if (curTab != TAB_NEXT || gd.live.active) {
    lv_obj_update_layout(body);
    if (keepScroll >= 0) lv_obj_scroll_to_y(body, keepScroll, LV_ANIM_OFF);
    else if (anchor) lv_obj_scroll_to_y(body, max<int32_t>(0, lv_obj_get_y(anchor) - 24), LV_ANIM_OFF);
  }
  tabChanged = false;
}
