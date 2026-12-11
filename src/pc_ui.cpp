#include "pc_ui.h"
#include <Arduino.h>
#include "pclink.h"
#include "fonts.h"
#include "icons.h"
#include "theme.h"
#include "board_pins.h"

enum { TAB_MUSIC, TAB_SYS, TAB_COUNT };
static const char *TAB_NAMES[TAB_COUNT] = {ICON_MUSIC "  Musik", ICON_CPU "  System"};

static const int BODY_Y = 32;
static const int BODY_H = LCD_H - TOP_H - NAV_H - BODY_Y;

static lv_obj_t *tabBtns[TAB_COUNT];
static lv_obj_t *pages[TAB_COUNT];
static int curTab = TAB_MUSIC;
static uint32_t lastVer = UINT32_MAX;

// ---------- Helfer ----------
static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *f, lv_color_t c, const char *text = "") {
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, c, 0);
  lv_label_set_text(l, text);
  return l;
}

static lv_obj_t *panel(lv_obj_t *parent, int w, int h) {
  lv_obj_t *b = lv_obj_create(parent);
  lv_obj_set_size(b, w, h);
  lv_obj_set_style_bg_color(b, COL_PANEL, 0);
  lv_obj_set_style_border_width(b, 0, 0);
  lv_obj_set_style_radius(b, 10, 0);
  lv_obj_set_style_pad_all(b, 0, 0);
  lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
  return b;
}

static void setText(lv_obj_t *l, const String &s) {
  if (strcmp(lv_label_get_text(l), s.c_str())) lv_label_set_text(l, s.c_str());
}

static String mmss(uint32_t ms) {
  uint32_t s = ms / 1000;
  char b[12];
  if (s >= 3600) snprintf(b, sizeof(b), "%u:%02u:%02u", s / 3600, (s / 60) % 60, s % 60);
  else snprintf(b, sizeof(b), "%u:%02u", s / 60, s % 60);
  return b;
}

static String num1(float v) {   // 1 Nachkommastelle, deutsches Komma
  char b[16];
  snprintf(b, sizeof(b), "%.1f", v);
  for (char *p = b; *p; p++) if (*p == '.') *p = ',';
  return b;
}

static String rate(float bps) {
  if (bps >= 1024 * 1024) return num1(bps / 1048576.0f) + " MB/s";
  if (bps >= 1024) return String((int)(bps / 1024)) + " KB/s";
  return String((int)bps) + " B/s";
}

static lv_color_t loadColor(float pct) {
  return pct >= 85 ? COL_ERR : pct >= 60 ? COL_WARN : COL_LIVE;
}

// sanfte Uebergaenge fuer Ringe und Balken
static void animArc(lv_obj_t *arc, int to) {
  int from = lv_arc_get_value(arc);
  if (from == to) return;
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, arc);
  lv_anim_set_values(&a, from, to);
  lv_anim_set_duration(&a, 400);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_set_exec_cb(&a, [](void *o, int32_t v) { lv_arc_set_value((lv_obj_t *)o, v); });
  lv_anim_start(&a);
}

static void updateTabStyles() {
  for (int i = 0; i < TAB_COUNT; i++) {
    lv_obj_set_style_bg_color(tabBtns[i], i == curTab ? COL_PC : COL_PANEL2, 0);
    if (i == curTab) lv_obj_remove_flag(pages[i], LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(pages[i], LV_OBJ_FLAG_HIDDEN);
  }
}

static void selectTab(int i) {
  curTab = i;
  updateTabStyles();
  lastVer = UINT32_MAX;
}

// ====================================================================
// Musik
// ====================================================================
static lv_obj_t *mEmpty, *mPlayer;
static lv_obj_t *mCover, *mCoverPh, *mApp, *mTitle, *mArtist, *mAlbum, *mBar, *mPos, *mDur, *mPlayLbl;
static uint32_t shownCover = 0;
static bool optimisticPlaying = false;
static uint32_t optimisticUntil = 0;

static lv_obj_t *ctrlButton(lv_obj_t *parent, const char *icon, int w, lv_color_t bg, const char *cmd, lv_obj_t **lblOut = nullptr) {
  lv_obj_t *b = lv_button_create(parent);
  lv_obj_set_size(b, w, 40);
  lv_obj_set_style_radius(b, 20, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_set_style_bg_color(b, bg, 0);
  lv_obj_set_style_bg_color(b, COL_PANEL3, LV_STATE_PRESSED);
  lv_obj_t *l = label(b, F18, COL_TEXT, icon);
  lv_obj_center(l);
  lv_obj_add_event_cb(b, [](lv_event_t *e) {
    const char *c = (const char *)lv_event_get_user_data(e);
    static const char *lastCmd = nullptr;
    static uint32_t lastAt = 0;
    if (c == lastCmd && millis() - lastAt < 350) return;   // Doppeltipp/Prellen: nur einmal senden
    lastCmd = c;
    lastAt = millis();
    pclink_send_cmd(c);
    if (!strcmp(c, "pp")) {   // sofort umschalten, der PC bestaetigt kurz danach
      optimisticPlaying = !pclink_media().playing;
      optimisticUntil = millis() + 1500;
      lastVer = UINT32_MAX;
    }
  }, LV_EVENT_CLICKED, (void *)cmd);
  if (lblOut) *lblOut = l;
  return b;
}

static void buildMusic(lv_obj_t *page) {
  // leerer Zustand
  mEmpty = lv_obj_create(page);
  lv_obj_set_size(mEmpty, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_opa(mEmpty, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(mEmpty, 0, 0);
  lv_obj_remove_flag(mEmpty, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(mEmpty, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(mEmpty, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  label(mEmpty, F24, COL_DIM, ICON_MUSIC);
  label(mEmpty, F18, COL_TEXT, "Keine Wiedergabe");
  lv_obj_t *h = label(mEmpty, F14, COL_DIM, "Starte Musik in Spotify, YouTube Music oder einem anderen Player.");
  lv_obj_set_style_pad_top(h, 4, 0);

  // Player
  mPlayer = lv_obj_create(page);
  lv_obj_set_size(mPlayer, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_opa(mPlayer, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(mPlayer, 0, 0);
  lv_obj_set_style_pad_all(mPlayer, 0, 0);
  lv_obj_remove_flag(mPlayer, LV_OBJ_FLAG_SCROLLABLE);

  const int CS = 136, CX = 12, CY = (BODY_H - CS) / 2;
  mCoverPh = panel(mPlayer, CS, CS);
  lv_obj_set_pos(mCoverPh, CX, CY);
  lv_obj_set_style_bg_color(mCoverPh, COL_PANEL2, 0);
  lv_obj_t *ph = label(mCoverPh, F24, COL_DIM, ICON_MUSIC);
  lv_obj_center(ph);
  mCover = lv_image_create(mPlayer);
  lv_obj_set_pos(mCover, CX, CY);
  lv_obj_set_size(mCover, CS, CS);
  lv_obj_set_style_radius(mCover, 10, 0);
  lv_obj_set_style_clip_corner(mCover, true, 0);
  lv_obj_add_flag(mCover, LV_OBJ_FLAG_HIDDEN);

  const int RX = CX + CS + 16, RW = LCD_W - RX - 12;
  mApp = label(mPlayer, F14, COL_PC, "");
  lv_obj_set_pos(mApp, RX, 4);
  mTitle = label(mPlayer, F24, COL_TEXT, "");
  lv_label_set_long_mode(mTitle, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(mTitle, RW);
  lv_obj_set_pos(mTitle, RX, 21);
  mArtist = label(mPlayer, F18, COL_TEXT, "");
  lv_label_set_long_mode(mArtist, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(mArtist, RW);
  lv_obj_set_pos(mArtist, RX, 49);
  mAlbum = label(mPlayer, F14, COL_DIM, "");
  lv_label_set_long_mode(mAlbum, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(mAlbum, RW);
  lv_obj_set_pos(mAlbum, RX, 71);

  mBar = lv_bar_create(mPlayer);
  lv_obj_set_size(mBar, RW, 6);
  lv_obj_set_pos(mBar, RX, 96);
  lv_bar_set_range(mBar, 0, 1000);
  lv_obj_set_style_bg_color(mBar, COL_PANEL2, 0);
  lv_obj_set_style_bg_color(mBar, COL_PC, LV_PART_INDICATOR);
  mPos = label(mPlayer, F14, COL_DIM, "0:00");
  lv_obj_set_pos(mPos, RX, 104);
  mDur = label(mPlayer, F14, COL_DIM, "0:00");
  lv_obj_set_width(mDur, 80);
  lv_obj_set_style_text_align(mDur, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_pos(mDur, RX + RW - 80, 104);

  lv_obj_t *row = lv_obj_create(mPlayer);
  lv_obj_set_size(row, RW, 44);
  lv_obj_set_pos(row, RX, BODY_H - 46);
  lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(row, 0, 0);
  lv_obj_set_style_pad_all(row, 0, 0);
  lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(row, 18, 0);
  ctrlButton(row, ICON_PREV, 64, COL_PANEL2, "prev");
  ctrlButton(row, ICON_PLAY, 84, COL_PC, "pp", &mPlayLbl);
  ctrlButton(row, ICON_NEXT, 64, COL_PANEL2, "next");
}

static void updateMusic(bool changed) {
  const PcMedia &m = pclink_media();
  if (!m.active) {
    lv_obj_remove_flag(mEmpty, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(mPlayer, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  lv_obj_add_flag(mEmpty, LV_OBJ_FLAG_HIDDEN);
  lv_obj_remove_flag(mPlayer, LV_OBJ_FLAG_HIDDEN);
  bool playing = (int32_t)(optimisticUntil - millis()) > 0 ? optimisticPlaying : m.playing;
  if (changed) {
    setText(mApp, m.app);
    setText(mTitle, m.title.length() ? m.title : String("Unbekannter Titel"));
    setText(mArtist, m.artist);
    setText(mAlbum, m.album);
    const lv_image_dsc_t *cv = pclink_image(m.coverId);
    uint32_t want = cv ? m.coverId : 0;
    if (want != shownCover) {
      shownCover = want;
      if (cv) {
        lv_image_set_src(mCover, cv);
        lv_obj_remove_flag(mCover, LV_OBJ_FLAG_HIDDEN);
      } else {
        lv_obj_add_flag(mCover, LV_OBJ_FLAG_HIDDEN);
        lv_image_set_src(mCover, nullptr);
      }
    }
  }
  setText(mPlayLbl, playing ? ICON_PAUSE : ICON_PLAY);
  uint32_t pos = m.posNow();
  setText(mPos, mmss(pos));
  setText(mDur, m.durMs ? mmss(m.durMs) : String("--:--"));
  lv_bar_set_value(mBar, m.durMs ? (int32_t)((uint64_t)pos * 1000 / m.durMs) : 0, LV_ANIM_OFF);
}

// ====================================================================
// System-Dashboard
// ====================================================================
struct Gauge { lv_obj_t *arc, *pct, *title, *sub; };
static Gauge gCpu, gGpu, gRam;
static lv_obj_t *vBar, *vTxt, *nDown, *nUp, *nChart, *iInet, *iUpt, *wProc, *wTitle;
static lv_chart_series_t *serDown, *serUp;
static lv_obj_t *dName[3], *dBar[3], *dTxt[3], *dTile;
static lv_obj_t *muCover, *muTitle, *muArtist, *muState;
static uint32_t muShownCover = 0;

static const int TILE_W = (LCD_W - 4 * 6) / 3, TILE_H = 76;

static Gauge makeGauge(lv_obj_t *parent, const char *title) {
  Gauge g;
  lv_obj_t *t = panel(parent, TILE_W, TILE_H);
  g.arc = lv_arc_create(t);
  lv_obj_set_size(g.arc, 60, 60);
  lv_obj_align(g.arc, LV_ALIGN_LEFT_MID, 8, 0);
  lv_arc_set_rotation(g.arc, 135);
  lv_arc_set_bg_angles(g.arc, 0, 270);
  lv_arc_set_range(g.arc, 0, 100);
  lv_arc_set_value(g.arc, 0);
  lv_obj_remove_style(g.arc, NULL, LV_PART_KNOB);
  lv_obj_remove_flag(g.arc, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_width(g.arc, 6, 0);
  lv_obj_set_style_arc_width(g.arc, 6, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(g.arc, COL_PANEL2, 0);
  lv_obj_set_style_arc_color(g.arc, COL_LIVE, LV_PART_INDICATOR);
  g.pct = label(t, F14, COL_TEXT, "–");
  lv_obj_align_to(g.pct, g.arc, LV_ALIGN_CENTER, 0, 0);
  g.title = label(t, F14, COL_DIM, title);
  lv_obj_set_pos(g.title, 76, 12);
  g.sub = label(t, F18, COL_TEXT, "");
  lv_label_set_long_mode(g.sub, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(g.sub, TILE_W - 80);
  lv_obj_set_pos(g.sub, 76, 34);
  return g;
}

static void setGauge(Gauge &g, float pct, const String &sub) {
  if (pct < 0) {
    setText(g.pct, "–");
    animArc(g.arc, 0);
  } else {
    setText(g.pct, String((int)(pct + 0.5f)) + "%");
    lv_obj_set_style_arc_color(g.arc, loadColor(pct), LV_PART_INDICATOR);
    animArc(g.arc, (int)(pct + 0.5f));
  }
  lv_obj_align_to(g.pct, g.arc, LV_ALIGN_CENTER, 0, 0);
  setText(g.sub, sub);
}

static String tempText(float t) {
  return t < 0 ? String(ICON_TEMP " n. v.") : String(ICON_TEMP " ") + String((int)(t + 0.5f)) + " °C";
}

static void buildSystem(lv_obj_t *page) {
  lv_obj_add_flag(page, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(page, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(page, LV_SCROLLBAR_MODE_ACTIVE);
  lv_obj_set_flex_flow(page, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_style_pad_all(page, 6, 0);
  lv_obj_set_style_pad_top(page, 2, 0);
  lv_obj_set_style_pad_row(page, 6, 0);
  lv_obj_set_style_pad_column(page, 6, 0);

  gCpu = makeGauge(page, ICON_CPU " CPU");
  gGpu = makeGauge(page, ICON_PC " GPU");
  gRam = makeGauge(page, ICON_RAM " RAM");

  // VRAM
  lv_obj_t *t = panel(page, TILE_W, TILE_H);
  label(t, F14, COL_DIM, ICON_RAM " VRAM");
  lv_obj_set_pos(lv_obj_get_child(t, -1), 10, 8);
  vTxt = label(t, F18, COL_TEXT, "–");
  lv_obj_set_pos(vTxt, 10, 28);
  vBar = lv_bar_create(t);
  lv_obj_set_size(vBar, TILE_W - 20, 8);
  lv_obj_set_pos(vBar, 10, 58);
  lv_bar_set_range(vBar, 0, 1000);
  lv_obj_set_style_bg_color(vBar, COL_PANEL2, 0);
  lv_obj_set_style_bg_color(vBar, COL_PC, LV_PART_INDICATOR);
  lv_obj_set_style_anim_duration(vBar, 400, 0);

  // Netzwerk mit Verlauf
  t = panel(page, TILE_W, TILE_H);
  nDown = label(t, F14, COL_LIVE, ICON_DOWN " –");
  lv_obj_set_pos(nDown, 10, 6);
  nUp = label(t, F14, COL_PC, ICON_UP " –");
  lv_obj_set_pos(nUp, 10, 23);
  nChart = lv_chart_create(t);
  lv_obj_set_size(nChart, TILE_W - 16, 30);
  lv_obj_set_pos(nChart, 8, 42);
  lv_chart_set_type(nChart, LV_CHART_TYPE_LINE);
  lv_chart_set_point_count(nChart, 30);
  lv_chart_set_div_line_count(nChart, 0, 0);
  lv_obj_set_style_bg_opa(nChart, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(nChart, 0, 0);
  lv_obj_set_style_pad_all(nChart, 0, 0);
  lv_obj_set_style_size(nChart, 0, 0, LV_PART_INDICATOR);   // keine Punkte
  lv_obj_set_style_line_width(nChart, 2, LV_PART_ITEMS);
  serDown = lv_chart_add_series(nChart, COL_LIVE, LV_CHART_AXIS_PRIMARY_Y);
  serUp = lv_chart_add_series(nChart, COL_PC, LV_CHART_AXIS_PRIMARY_Y);

  // Internet + Laufzeit
  t = panel(page, TILE_W, TILE_H);
  iInet = label(t, F14, COL_DIM, ICON_GLOBE " Internet");
  lv_obj_set_pos(iInet, 10, 10);
  label(t, F14, COL_DIM, ICON_CLOCK " Laufzeit");
  lv_obj_set_pos(lv_obj_get_child(t, -1), 10, 32);
  iUpt = label(t, F18, COL_TEXT, "–");
  lv_obj_set_pos(iUpt, 10, 49);

  // Laufwerke
  dTile = panel(page, LCD_W - 12, 58);
  for (int i = 0; i < 3; i++) {
    int x = 10 + i * ((LCD_W - 12) / 3);
    dName[i] = label(dTile, F14, COL_DIM, "");
    lv_obj_set_pos(dName[i], x, 6);
    dTxt[i] = label(dTile, F14, COL_TEXT, "");
    lv_obj_set_pos(dTxt[i], x + 34, 6);
    dBar[i] = lv_bar_create(dTile);
    lv_obj_set_size(dBar[i], (LCD_W - 12) / 3 - 20, 8);
    lv_obj_set_pos(dBar[i], x, 34);
    lv_bar_set_range(dBar[i], 0, 1000);
    lv_obj_set_style_bg_color(dBar[i], COL_PANEL2, 0);
  }

  // Aktives Fenster
  t = panel(page, LCD_W - 12, 46);
  wProc = label(t, F14, COL_DIM, ICON_WINDOW " Aktives Fenster");
  lv_obj_set_pos(wProc, 10, 4);
  wTitle = label(t, F14, COL_TEXT, "–");
  lv_label_set_long_mode(wTitle, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(wTitle, LCD_W - 32);
  lv_obj_set_pos(wTitle, 10, 23);

  // Musik (antippen -> Musikansicht)
  t = panel(page, LCD_W - 12, 60);
  lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_bg_color(t, COL_PANEL3, LV_STATE_PRESSED);
  lv_obj_add_event_cb(t, [](lv_event_t *) { selectTab(TAB_MUSIC); }, LV_EVENT_CLICKED, NULL);
  muCover = lv_image_create(t);
  lv_obj_set_pos(muCover, 8, 6);
  lv_obj_set_size(muCover, 48, 48);
  lv_image_set_inner_align(muCover, LV_IMAGE_ALIGN_CENTER);
  lv_image_set_scale(muCover, 256 * 48 / 136);
  lv_obj_set_style_radius(muCover, 6, 0);
  lv_obj_set_style_clip_corner(muCover, true, 0);
  lv_obj_remove_flag(muCover, LV_OBJ_FLAG_CLICKABLE);
  muTitle = label(t, F14, COL_TEXT, "Keine Wiedergabe");
  lv_label_set_long_mode(muTitle, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(muTitle, LCD_W - 120);
  lv_obj_set_pos(muTitle, 66, 10);
  muArtist = label(t, F14, COL_DIM, "");
  lv_label_set_long_mode(muArtist, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(muArtist, LCD_W - 120);
  lv_obj_set_pos(muArtist, 66, 30);
  muState = label(t, F18, COL_PC, ICON_MUSIC);
  lv_obj_align(muState, LV_ALIGN_RIGHT_MID, -14, 0);
}

static void updateSystem() {
  const PcSys &s = pclink_sys();
  if (!s.valid) return;
  setGauge(gCpu, s.cpu, tempText(s.cpuTemp));
  setGauge(gGpu, s.gpu, tempText(s.gpuTemp));
  setGauge(gRam, s.ramTotal > 0 ? s.ramUsed * 100 / s.ramTotal : -1, num1(s.ramUsed) + "/" + String((int)(s.ramTotal + 0.5f)) + " GB");

  if (s.vramTotal > 0) {
    setText(vTxt, num1(s.vramUsed / 1024) + " / " + num1(s.vramTotal / 1024) + " GB");
    lv_bar_set_value(vBar, (int32_t)(s.vramUsed * 1000 / s.vramTotal), LV_ANIM_ON);
    lv_obj_set_style_bg_color(vBar, loadColor(s.vramUsed * 100 / s.vramTotal), LV_PART_INDICATOR);
  } else {
    setText(vTxt, "n. v.");
  }

  setText(nDown, String(ICON_DOWN " ") + rate(s.down));
  setText(nUp, String(ICON_UP " ") + rate(s.up));
  float mx = 1024;
  for (int i = 0; i < 30; i++) mx = max(mx, max(s.netHist[i], s.netHistUp[i]));
  lv_chart_set_range(nChart, LV_CHART_AXIS_PRIMARY_Y, 0, 1000);
  for (int i = 0; i < 30; i++) {
    lv_chart_set_value_by_id(nChart, serDown, i, (int32_t)(s.netHist[i] * 1000 / mx));
    lv_chart_set_value_by_id(nChart, serUp, i, (int32_t)(s.netHistUp[i] * 1000 / mx));
  }
  lv_chart_refresh(nChart);

  setText(iInet, s.internet == 1 ? String(ICON_GLOBE " Internet: online") : s.internet == 0 ? String(ICON_GLOBE " Internet: offline")
                                                                                        : String(ICON_GLOBE " Internet: ?"));
  lv_obj_set_style_text_color(iInet, s.internet == 1 ? COL_LIVE : s.internet == 0 ? COL_ERR : COL_DIM, 0);
  uint32_t u = s.uptimeS;
  String ut = u >= 86400 ? String(u / 86400) + " T " + String((u / 3600) % 24) + " h" : String(u / 3600) + " h " + String((u / 60) % 60) + " min";
  setText(iUpt, ut);

  for (int i = 0; i < 3; i++) {
    bool on = i < (int)s.disks.size();
    lv_obj_t *objs[3] = {dName[i], dTxt[i], dBar[i]};
    for (auto *o : objs) {
      if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
      else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    }
    if (!on) continue;
    const PcDisk &d = s.disks[i];
    float pct = d.totalGb > 0 ? d.usedGb * 100 / d.totalGb : 0;
    setText(dName[i], String(ICON_DISK " ") + d.name);
    setText(dTxt[i], String((int)d.usedGb) + "/" + String((int)d.totalGb) + " GB");
    lv_bar_set_value(dBar[i], (int32_t)(pct * 10), LV_ANIM_ON);
    lv_obj_set_style_bg_color(dBar[i], loadColor(pct), LV_PART_INDICATOR);
  }

  setText(wProc, String(ICON_WINDOW " ") + (s.process.length() ? s.process : String("Aktives Fenster")));
  setText(wTitle, s.window.length() ? s.window : String("–"));

  const PcMedia &m = pclink_media();
  setText(muTitle, m.active ? m.title : String("Keine Wiedergabe"));
  setText(muArtist, m.active ? m.artist : String(""));
  setText(muState, m.active ? (m.playing ? ICON_PLAY : ICON_PAUSE) : ICON_MUSIC);
  const lv_image_dsc_t *cv = m.active ? pclink_image(m.coverId) : nullptr;
  uint32_t want = cv ? m.coverId : 0;
  if (want != muShownCover) {
    muShownCover = want;
    lv_image_set_src(muCover, cv);
  }
}

// ====================================================================
void pcui_create(lv_obj_t *parent) {
  const int TAB_W = 110, TAB_H = 26;
  for (int i = 0; i < TAB_COUNT; i++) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, TAB_W, TAB_H);
    lv_obj_set_pos(b, 4 + i * (TAB_W + 5), 3);
    lv_obj_set_style_radius(b, 13, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_t *l = label(b, F14, COL_TEXT, TAB_NAMES[i]);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, [](lv_event_t *e) { selectTab((int)(intptr_t)lv_event_get_user_data(e)); }, LV_EVENT_CLICKED,
                        (void *)(intptr_t)i);
    tabBtns[i] = b;

    lv_obj_t *p = lv_obj_create(parent);
    lv_obj_set_pos(p, 0, BODY_Y);
    lv_obj_set_size(p, LCD_W, BODY_H);
    lv_obj_set_style_bg_opa(p, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(p, 0, 0);
    lv_obj_set_style_radius(p, 0, 0);
    lv_obj_set_style_pad_all(p, 0, 0);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    pages[i] = p;
  }
  buildMusic(pages[TAB_MUSIC]);
  buildSystem(pages[TAB_SYS]);
  updateTabStyles();
}

void pcui_show_music() { selectTab(TAB_MUSIC); }

void pcui_update() {
  uint32_t v = pclink_version();
  bool changed = v != lastVer;
  lastVer = v;
  if (curTab == TAB_MUSIC) updateMusic(changed);
  else if (changed) updateSystem();
}
