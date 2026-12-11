#include "ui.h"
#include <Arduino.h>
#include <lvgl.h>
#include <time.h>
#include "board_pins.h"
#include "fonts.h"
#include "icons.h"
#include "net.h"
#include "settings.h"
#include "display.h"
#include "touch.h"
#include "theme.h"
#include "football_ui.h"
#include "motogp_ui.h"
#include "pc_ui.h"
#include "claude_ui.h"
#include "notify_ui.h"
#include "claude_alert.h"
#include "perm_ui.h"
#include "football_notify.h"
#include <ArduinoJson.h>
#include "keys_ui.h"
#include "home_ui.h"
#include <vector>
#include "motogp.h"
#include "pclink.h"
#include "football.h"
#include "motogp.h"

static lv_obj_t *scr_main, *scr_settings, *scr_portal, *scr_saver;
static lv_obj_t *sv_box, *sv_clock, *sv_date, *sv_gp, *sv_fb;
static lv_obj_t *mode_cont[6];   // Inhaltsbereiche der Modi (Index = AppMode)
static lv_obj_t *mode_btn[6];
static lv_obj_t *lbl_title, *lbl_clock, *lbl_wifi;
static lv_obj_t *lbl_tok, *lbl_tokd;   // lbl_tokd: gruenes "+1.234" daneben       // Claude-Modus: Gesamt-Tokens neben dem Titel
static lv_obj_t *portal_back, *portal_status;
static bool portal_by_user = false;   // Einrichtung von Hand geoeffnet (WLAN-Symbol)
static lv_obj_t *lbl_info;      // Einstellungen: Geraeteinfo
static lv_obj_t *slider_bri, *lbl_bri;

// ---------- Helfer ----------
static void set_text(lv_obj_t *lbl, const String &s) {
  String t = tr(s);
  if (strcmp(lv_label_get_text(lbl), t.c_str())) lv_label_set_text(lbl, t.c_str());   // nur bei Aenderung neu zeichnen
}

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *text = "") {
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, color, 0);
  set_text(l, text);
  return l;
}

static lv_obj_t *make_screen() {
  lv_obj_t *s = lv_obj_create(NULL);
  lv_obj_set_style_bg_color(s, COL_BG, 0);
  lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
  lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE);
  return s;
}

static lv_obj_t *make_bar(lv_obj_t *parent, int y, int h) {
  lv_obj_t *b = lv_obj_create(parent);
  lv_obj_set_pos(b, 0, y);
  lv_obj_set_size(b, LCD_W, h);
  lv_obj_set_style_bg_color(b, COL_PANEL, 0);
  lv_obj_set_style_border_width(b, 0, 0);
  lv_obj_set_style_radius(b, 0, 0);
  lv_obj_set_style_pad_all(b, 0, 0);
  lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
  return b;
}

static lv_obj_t *make_button(lv_obj_t *parent, const char *text, lv_color_t color, lv_event_cb_t cb) {
  lv_obj_t *b = lv_button_create(parent);
  lv_obj_set_style_bg_color(b, color, 0);
  lv_obj_set_style_radius(b, 8, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_t *l = make_label(b, F14, COL_TEXT, text);
  lv_obj_center(l);
  if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
  return b;
}

// ---------- Hauptbildschirm ----------
// Modi: Fussball immer; MotoGP rund um GP-Wochenenden; PC, Claude und Shortcuts nur, solange das
// Begleitprogramm (pclink) Herzschlaege schickt - reine Stromversorgung ueber USB zaehlt nicht.
static const int MODE_N = 6;
static const char *MODE_TITLE[MODE_N] = {ICON_FOOTBALL " Fußball", ICON_MOTO " MotoGP", ICON_PC " PC", ICON_ROBOT " Claude",
                                         ICON_KEYBOARD " Shortcuts", LV_SYMBOL_HOME " Start"};
static const char *MODE_ICON[MODE_N] = {ICON_FOOTBALL, ICON_MOTO, ICON_PC, ICON_ROBOT, ICON_KEYBOARD, LV_SYMBOL_HOME};
static const char *MODE_KEY[MODE_N] = {"football", "motogp", "pc", "claude", "keys", "home"};
static lv_obj_t *mode_lbl[MODE_N];
static lv_color_t mode_color(int m) {
  return m == MODE_FOOTBALL ? COL_FB : m == MODE_MOTOGP ? COL_GP : m == MODE_PC ? COL_PC : m == MODE_CLAUDE ? COL_CLAUDE
         : m == MODE_HOME ? COL_ACCENT : COL_KEYS;
}
static bool gp_relevant = false;   // jede Minute aus motogp_relevant() (und beim Wechsel der Daten)
static bool mode_available(int m) {
  if (m == MODE_FOOTBALL) return true;
  if (m == MODE_MOTOGP) return gp_relevant;
  if (m == MODE_HOME) return home_available();
  return pclink_connected();
}

// Reihenfolge und Auswahl der Tabs: aus dem Profil (Editor), sonst Start + die bisherigen fuenf
static std::vector<int> tab_order() {
  static const int DEF[MODE_N] = {MODE_HOME, MODE_FOOTBALL, MODE_MOTOGP, MODE_PC, MODE_CLAUDE, MODE_KEYS};
  std::vector<int> out;
  const std::vector<String> &want = home_tabs();
  if (want.empty()) {
    for (int m : DEF) if (mode_available(m)) out.push_back(m);
  } else {
    for (auto &k : want)
      for (int m = 0; m < MODE_N; m++)
        if (k == MODE_KEY[m] && mode_available(m)) out.push_back(m);
  }
  if (out.empty()) out.push_back(MODE_FOOTBALL);   // Fussball ist immer da
  return out;
}

// angezeigter Modus: gespeicherter Modus, wenn er gerade verfuegbar und im Profil ist, sonst der erste Tab
static int shown_mode() {
  std::vector<int> o = tab_order();
  for (int m : o) if (m == cfg.mode) return m;
  return o[0];
}

static void layout_nav() {
  std::vector<int> o = tab_order();
  int n = o.size();
  int w = (LCD_W - 6 - n * 6) / n, x = 6;
  bool iconsOnly = n >= 5;   // ab fuenf Knoepfen nur Symbole, der Name steht oben in der Kopfzeile
  for (int m = 0; m < MODE_N; m++) lv_obj_add_flag(mode_btn[m], LV_OBJ_FLAG_HIDDEN);
  for (int m : o) {
    set_text(mode_lbl[m], iconsOnly ? MODE_ICON[m] : MODE_TITLE[m]);
    lv_obj_remove_flag(mode_btn[m], LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_size(mode_btn[m], w, NAV_H - 8);
    lv_obj_set_pos(mode_btn[m], x, 4);
    x += w + 6;
  }
}

static void apply_mode() {
  int sm = shown_mode();
  String title = MODE_TITLE[sm];
  if ((sm == MODE_PC || sm == MODE_KEYS) && pclink_pc_name().length()) title += "  " + pclink_pc_name();   // welcher PC
  set_text(lbl_title, title);
  lv_obj_set_style_text_color(lbl_title, mode_color(sm), 0);
  for (int m = 0; m < MODE_N; m++) {
    if (m == sm) lv_obj_remove_flag(mode_cont[m], LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(mode_cont[m], LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(mode_btn[m], m == sm ? mode_color(m) : COL_PANEL2, 0);
  }
  layout_nav();
}

static void set_mode(uint8_t m) {
  if (cfg.mode == m && shown_mode() == m) return;
  cfg.mode = m;
  settings_save();
  apply_mode();
}

static void build_main() {
  scr_main = make_screen();

  lv_obj_t *top = make_bar(scr_main, 0, TOP_H);
  lbl_title = make_label(top, F18, COL_FB);
  lv_obj_align(lbl_title, LV_ALIGN_LEFT_MID, 12, 0);

  lv_obj_t *gear = lv_button_create(top);
  lv_obj_set_size(gear, 44, TOP_H);
  lv_obj_align(gear, LV_ALIGN_RIGHT_MID, 0, 0);
  lv_obj_set_style_bg_opa(gear, LV_OPA_TRANSP, 0);
  lv_obj_set_style_shadow_width(gear, 0, 0);
  lv_obj_t *gl = make_label(gear, F18, COL_TEXT, LV_SYMBOL_SETTINGS);
  lv_obj_center(gl);
  lv_obj_add_event_cb(gear, [](lv_event_t *) { lv_screen_load(scr_settings); }, LV_EVENT_CLICKED, NULL);

  lbl_wifi = make_label(top, F18, COL_DIM, LV_SYMBOL_WIFI);
  lv_obj_align(lbl_wifi, LV_ALIGN_RIGHT_MID, -48, 0);
  // ohne Verbindung: WLAN-Symbol antippen -> Einrichtung (erscheint sonst nicht mehr von selbst)
  lv_obj_add_flag(lbl_wifi, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_ext_click_area(lbl_wifi, 12);
  lv_obj_add_event_cb(lbl_wifi, [](lv_event_t *) {
    if (net_state() == NET_ONLINE) return;
    portal_by_user = true;
    net_start_portal();   // Hotspot nur auf Wunsch (laeuft nicht mehr von selbst im Hintergrund)
    lv_screen_load(scr_portal);
  }, LV_EVENT_CLICKED, NULL);
  lbl_clock = make_label(top, F18, COL_TEXT, "--:--");
  lv_obj_align(lbl_clock, LV_ALIGN_RIGHT_MID, -82, 0);

  // Inhaltsbereiche
  auto make_content = [](lv_obj_t *parent) {
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_set_pos(c, 0, TOP_H);
    lv_obj_set_size(c, LCD_W, LCD_H - TOP_H - NAV_H);
    lv_obj_set_style_bg_opa(c, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(c, 0, 0);
    lv_obj_set_style_radius(c, 0, 0);
    lv_obj_set_style_pad_all(c, 0, 0);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    return c;
  };
  mode_cont[MODE_FOOTBALL] = make_content(scr_main);
  fbui_create(mode_cont[MODE_FOOTBALL]);
  mode_cont[MODE_MOTOGP] = make_content(scr_main);
  gpui_create(mode_cont[MODE_MOTOGP]);
  mode_cont[MODE_PC] = make_content(scr_main);
  pcui_create(mode_cont[MODE_PC]);
  mode_cont[MODE_CLAUDE] = make_content(scr_main);
  clui_create(mode_cont[MODE_CLAUDE]);
  mode_cont[MODE_KEYS] = make_content(scr_main);
  keysui_create(mode_cont[MODE_KEYS]);
  mode_cont[MODE_HOME] = make_content(scr_main);
  home_create(mode_cont[MODE_HOME], scr_main);
  // Vollbild-Seite: lange druecken -> naechster Tab
  home_set_exit([] {
    for (int m : tab_order()) if (m != MODE_HOME) { set_mode(m); return; }
  });

  // Claude: Gesamt-Tokens rechts neben dem Titel
  lbl_tok = make_label(top, F18, COL_TEXT, "");
  lv_obj_add_flag(lbl_tok, LV_OBJ_FLAG_HIDDEN);

  // Musik in der Kopfzeile (antippen -> Musikansicht)
  lbl_tokd = make_label(top, F14, COL_LIVE, "");
  lv_obj_set_style_opa(lbl_tokd, LV_OPA_TRANSP, 0);

  // Navigation unten: manueller Moduswechsel
  lv_obj_t *nav = make_bar(scr_main, LCD_H - NAV_H, NAV_H);
  for (int m = 0; m < MODE_N; m++) {
    mode_btn[m] = make_button(nav, MODE_TITLE[m], COL_PANEL2, nullptr);
    mode_lbl[m] = lv_obj_get_child(mode_btn[m], 0);
    lv_obj_add_event_cb(mode_btn[m], [](lv_event_t *e) { set_mode((uint8_t)(intptr_t)lv_event_get_user_data(e)); },
                        LV_EVENT_CLICKED, (void *)(intptr_t)m);
  }

  apply_mode();
}

// ---------- Einstellungen ----------
static void confirm_wifi_reset(lv_event_t *) {
  lv_obj_t *mb = lv_msgbox_create(NULL);
  lv_msgbox_add_title(mb, tr("WLAN zurücksetzen?").c_str());
  lv_msgbox_add_text(mb, tr("Die WLAN-Daten werden gelöscht und das Gerät startet neu. "
                            "Danach richtest du das WLAN über den Hotspot neu ein.").c_str());
  lv_obj_t *yes = lv_msgbox_add_footer_button(mb, tr("Zurücksetzen").c_str());
  lv_obj_set_style_bg_color(yes, COL_ERR, 0);
  lv_obj_add_event_cb(yes, [](lv_event_t *) { net_reset_wifi(); }, LV_EVENT_CLICKED, NULL);
  lv_obj_t *no = lv_msgbox_add_footer_button(mb, "Abbrechen");
  lv_obj_add_event_cb(no, [](lv_event_t *e) {
    lv_obj_t *btn = (lv_obj_t *)lv_event_get_target(e);
    lv_msgbox_close(lv_obj_get_parent(lv_obj_get_parent(btn)));
  }, LV_EVENT_CLICKED, NULL);
}

static void build_settings() {
  scr_settings = make_screen();

  lv_obj_t *top = make_bar(scr_settings, 0, TOP_H);
  lv_obj_t *back = lv_button_create(top);
  lv_obj_set_size(back, 44, TOP_H);
  lv_obj_align(back, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_set_style_bg_opa(back, LV_OPA_TRANSP, 0);
  lv_obj_set_style_shadow_width(back, 0, 0);
  lv_obj_t *bl = make_label(back, F18, COL_TEXT, LV_SYMBOL_LEFT);
  lv_obj_center(bl);
  lv_obj_add_event_cb(back, [](lv_event_t *) { lv_screen_load(scr_main); }, LV_EVENT_CLICKED, NULL);
  lv_obj_t *t = make_label(top, F18, COL_TEXT, "Einstellungen");
  lv_obj_align(t, LV_ALIGN_LEFT_MID, 48, 0);

  lbl_info = make_label(scr_settings, F14, COL_TEXT, "");
  lv_obj_set_pos(lbl_info, 16, TOP_H + 12);
  lv_obj_set_width(lbl_info, LCD_W - 32);

  lbl_bri = make_label(scr_settings, F14, COL_DIM, "");
  lv_obj_set_pos(lbl_bri, 16, TOP_H + 110);
  slider_bri = lv_slider_create(scr_settings);
  lv_slider_set_range(slider_bri, 5, 100);
  lv_obj_set_size(slider_bri, LCD_W - 190, 14);
  lv_obj_set_pos(slider_bri, 160, TOP_H + 112);
  lv_obj_add_event_cb(slider_bri, [](lv_event_t *) {
    cfg.brightness = lv_slider_get_value(slider_bri);
    lv_label_set_text_fmt(lbl_bri, "Helligkeit: %d %%", cfg.brightness);
    display_set_brightness(cfg.brightness);
  }, LV_EVENT_VALUE_CHANGED, NULL);
  lv_obj_add_event_cb(slider_bri, [](lv_event_t *) { settings_save(); }, LV_EVENT_RELEASED, NULL);

  lv_obj_t *b1 = make_button(scr_settings, "Touch kalibrieren", COL_PANEL2, [](lv_event_t *) {
    touch_calibrate();
    lv_obj_invalidate(lv_screen_active());
  });
  lv_obj_set_size(b1, 160, 40);
  lv_obj_set_pos(b1, 16, LCD_H - 56);
  lv_obj_t *b2 = make_button(scr_settings, "WLAN zurücksetzen", COL_ERR, confirm_wifi_reset);
  lv_obj_set_size(b2, 170, 40);
  lv_obj_set_pos(b2, 186, LCD_H - 56);
  lv_obj_t *b3 = make_button(scr_settings, "Neustart", COL_PANEL2, [](lv_event_t *) { ESP.restart(); });
  lv_obj_set_size(b3, 100, 40);
  lv_obj_set_pos(b3, 366, LCD_H - 56);

  lv_obj_add_event_cb(scr_settings, [](lv_event_t *) {
    lv_slider_set_value(slider_bri, cfg.brightness, LV_ANIM_OFF);
    lv_label_set_text_fmt(lbl_bri, "Helligkeit: %d %%", cfg.brightness);
  }, LV_EVENT_SCREEN_LOAD_START, NULL);
}

// ---------- WLAN-Einrichtung ----------
static void build_portal() {
  scr_portal = make_screen();
  lv_obj_t *t = make_label(scr_portal, F24, COL_TEXT, LV_SYMBOL_WIFI "  WLAN einrichten");
  lv_obj_set_pos(t, 20, 18);

  lv_obj_t *steps = make_label(scr_portal, F14, COL_TEXT,
      "1. Verbinde Handy oder PC mit dem WLAN\n"
      "    \"" AP_NAME "\"  (oder QR-Code scannen)\n\n"
      "2. Die Einrichtungsseite öffnet sich automatisch.\n"
      "    Falls nicht: http://192.168.4.1 aufrufen\n\n"
      "3. \"Configure WiFi\" wählen, dein Heim-WLAN\n"
      "    auswählen und das Passwort eingeben");
  lv_obj_set_pos(steps, 20, 64);
  lv_obj_set_width(steps, 300);

  lv_obj_t *qr = lv_qrcode_create(scr_portal);
  lv_qrcode_set_size(qr, 130);
  lv_qrcode_set_dark_color(qr, lv_color_black());
  lv_qrcode_set_light_color(qr, lv_color_white());
  const char *data = "WIFI:T:nopass;S:" AP_NAME ";;";
  lv_qrcode_update(qr, data, strlen(data));
  lv_obj_set_style_border_color(qr, lv_color_white(), 0);
  lv_obj_set_style_border_width(qr, 6, 0);
  lv_obj_align(qr, LV_ALIGN_RIGHT_MID, -24, 10);

  // Status unten links (z.B. "Hotspot kurz aus, neuer Versuch mit ...")
  portal_status = make_label(scr_portal, F14, COL_WARN, "");
  lv_obj_set_width(portal_status, 300);
  lv_label_set_long_mode(portal_status, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_align(portal_status, LV_ALIGN_BOTTOM_LEFT, 20, -10);

  // Zurueck - nur wenn schon ein WLAN gespeichert ist (sonst gibt es ohne Einrichtung nichts zu tun)
  portal_back = make_button(scr_portal, LV_SYMBOL_LEFT "  Zurück", COL_PANEL2, [](lv_event_t *) {
    portal_by_user = false;
    net_stop_portal();    // Hotspot aus, wieder mit dem gespeicherten WLAN versuchen
    lv_screen_load(scr_main);
  });
  lv_obj_set_size(portal_back, 110, 34);
  lv_obj_align(portal_back, LV_ALIGN_TOP_RIGHT, -12, 12);
}

// ---------- Bildschirmschoner (Uhr) ----------
static const char *WD_LONG[7] = {"Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag"};
static const char *WD_SHORT[7] = {"So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"};
static const char *MON_LONG[12] = {"Januar", "Februar", "März", "April", "Mai", "Juni",
                                   "Juli", "August", "September", "Oktober", "November", "Dezember"};

static String whenText(time_t t, time_t now) {
  struct tm a, b;
  localtime_r(&t, &a);
  localtime_r(&now, &b);
  char hm[6];
  strftime(hm, sizeof(hm), "%H:%M", &a);
  long days = (long)((t - now) / 86400);
  if (a.tm_yday == b.tm_yday && a.tm_year == b.tm_year) return String("heute ") + hm;
  if (days < 6) return String(WD_SHORT[a.tm_wday]) + " " + hm;
  return String(WD_SHORT[a.tm_wday]) + " " + a.tm_mday + "." + (a.tm_mon + 1) + ".";
}

// Laeuft gerade etwas, das man sehen will? (MotoGP-Session, Live-Spiel eines Lieblingsteams/angehefteten Spiels)
// Fuellt nebenbei die Texte fuer den Bildschirmschoner.
static bool live_and_texts(String *gpText, String *fbText) {
  time_t now = time(nullptr);
  bool live = false;

  static GpData gd;
  static uint32_t gdVer = 0;
  if (motogp_version() != gdVer) { gdVer = motogp_version(); motogp_snapshot(gd); }
  for (auto &e : gd.calendar) {
    if (e.end + 6 * 3600 < now) continue;
    String s;
    for (auto &ss : e.sessions) {
      if (ss.end <= now) continue;
      if (ss.start <= now) { live = true; s = "LIVE: " + gp_session_name_de(ss.code); }
      else s = gp_session_name_de(ss.code) + " " + whenText(ss.start, now);
      break;
    }
    if (s.isEmpty()) {
      long d = (long)((e.start - now + 86399) / 86400);
      s = e.start > now ? (d <= 1 ? String("ab morgen") : "in " + String(d) + " Tagen") : String("läuft");
    }
    if (gpText) *gpText = String(ICON_MOTO "  ") + e.title + "  |  " + s;
    break;
  }

  static std::vector<Match> ms;
  static uint32_t msVer = 0;
  if (football_version() != msVer) {
    msVer = football_version();
    String st;
    football_snapshot(ms, st);
  }
  const Match *best = nullptr;
  for (auto &m : ms) {
    bool mine = football_is_pinned(m.id) || football_is_favorite(m.homeId) || football_is_favorite(m.awayId);
    if (!mine || m.state == MS_POST) continue;
    if (m.state == MS_LIVE) { live = true; best = &m; break; }
    if (!best || m.kickoff < best->kickoff) best = &m;
  }
  if (fbText) {
    if (!best) *fbText = "";
    else if (best->state == MS_LIVE)
      *fbText = String(ICON_FOOTBALL "  LIVE ") + best->home + " " + best->homeScore + ":" + best->awayScore + " " + best->away;
    else
      *fbText = String(ICON_FOOTBALL "  ") + best->home + " – " + best->away + "  |  " + whenText(best->kickoff, now);
  }
  return live;
}

static void saver_refresh() {
  time_t now = time(nullptr);
  struct tm t;
  localtime_r(&now, &t);
  char hm[6];
  strftime(hm, sizeof(hm), "%H:%M", &t);
  lv_label_set_text(sv_clock, hm);
  set_text(sv_date, String(WD_LONG[t.tm_wday]) + ", " + t.tm_mday + ". " + MON_LONG[t.tm_mon] + " " + (t.tm_year + 1900));
  String gp, fb;
  live_and_texts(&gp, &fb);
  set_text(sv_gp, gp);
  set_text(sv_fb, fb);
  // Inhalt jede Minute leicht verschieben (schont das Display, wirkt lebendiger)
  static const int8_t OFS[6][2] = {{0, 0}, {-14, -6}, {12, 8}, {-8, 10}, {14, -8}, {6, 4}};
  lv_obj_align(sv_box, LV_ALIGN_CENTER, OFS[t.tm_min % 6][0], OFS[t.tm_min % 6][1]);
}

static void build_saver() {
  scr_saver = make_screen();
  lv_obj_set_style_bg_color(scr_saver, lv_color_black(), 0);
  lv_obj_add_flag(scr_saver, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(scr_saver, [](lv_event_t *) { lv_screen_load(scr_main); }, LV_EVENT_CLICKED, NULL);
  sv_box = lv_obj_create(scr_saver);
  lv_obj_set_size(sv_box, 440, LV_SIZE_CONTENT);
  lv_obj_set_style_bg_opa(sv_box, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(sv_box, 0, 0);
  lv_obj_set_style_pad_all(sv_box, 0, 0);
  lv_obj_remove_flag(sv_box, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(sv_box, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_flex_flow(sv_box, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(sv_box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  sv_clock = make_label(sv_box, FCLOCK, COL_TEXT, "--:--");
  sv_date = make_label(sv_box, F18, COL_DIM, "");
  lv_obj_set_style_pad_bottom(sv_date, 14, 0);
  sv_gp = make_label(sv_box, F14, COL_TEXT, "");
  sv_fb = make_label(sv_box, F14, COL_TEXT, "");
  for (lv_obj_t *l : {sv_gp, sv_fb}) {
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_max_width(l, 440, 0);
  }
}

// im ui_update(): Bildschirmschoner ein-/ausschalten
static void saver_check(lv_obj_t *act) {
  static uint32_t lastCheck = 0;
  static bool live = false;
  if (millis() - lastCheck < 1000) return;
  lastCheck = millis();
  static uint32_t lastLive = 0;
  if (millis() - lastLive > 15000 || act == scr_saver) {   // Live-Status alle 15 s, im Schoner jede Sekunde
    lastLive = millis();
    live = live_and_texts(nullptr, nullptr);
  }
  if (act == scr_main) {
    if (cfg.saverMin && time_valid() && !live && lv_display_get_inactive_time(NULL) > cfg.saverMin * 60000UL) {
      saver_refresh();
      lv_screen_load(scr_saver);
    }
  } else if (act == scr_saver) {
    if (live || !cfg.saverMin) { lv_screen_load(scr_main); return; }
    static int lastMin = -1;
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    if (t.tm_min != lastMin) { lastMin = t.tm_min; saver_refresh(); }
  }
}

// ---------- oeffentlich ----------
void ui_init() {
  lv_display_t *d = lv_display_get_default();
  lv_theme_t *th = lv_theme_default_init(d, lv_palette_main(LV_PALETTE_BLUE), lv_palette_main(LV_PALETTE_RED), true, F14);
  lv_display_set_theme(d, th);
  home_begin();   // Theme aus dem Speicher laden, bevor die Ansichten gebaut werden
  build_main();
  build_settings();
  build_portal();
  build_saver();
  lv_screen_load(scr_main);
  notify_begin();
  perm_begin();
  notify_set_claude_action(ui_open_claude);   // Claude-Meldung antippen -> PC-Fenster + Claude-Tab
}

void ui_open_claude(const String &key) {
  JsonDocument d;
  d["t"] = "claude_open";
  d["key"] = key;
  String s;
  serializeJson(d, s);
  pclink_send_json(s);
  ui_show_mode(MODE_CLAUDE);
}

void ui_show_mode(int mode) {
  if (lv_screen_active() != scr_main) lv_screen_load(scr_main);
  set_mode((uint8_t)mode);
}

void ui_update() {
  notify_loop();
  clalert_loop();
  perm_loop();
  fbnotify_loop();
  NetState ns = net_state();
  lv_obj_t *act = lv_screen_active();
  // Einrichtungsbildschirm von selbst nur bei der Ersteinrichtung (kein WLAN gespeichert).
  // Ist das gespeicherte WLAN nur nicht erreichbar, bleibt die normale Ansicht; der Hotspot laeuft im Hintergrund.
  bool saved = net_wifi_saved();
  if (ns == NET_PORTAL && !saved && act != scr_portal) lv_screen_load(scr_portal);
  else if (act == scr_portal && (ns == NET_ONLINE || (saved && !portal_by_user))) {
    portal_by_user = false;
    lv_screen_load(scr_main);
  } else saver_check(act);
  if (act == scr_portal) {
    if (saved) lv_obj_remove_flag(portal_back, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(portal_back, LV_OBJ_FLAG_HIDDEN);
    set_text(portal_status, ns == NET_PORTAL ? String("") : String("Hotspot startet …"));
  }

  // Uhr & Datum
  static int lastMin = -1;
  if (time_valid()) {
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    if (t.tm_min != lastMin) {
      lastMin = t.tm_min;
      char hm[8];
      strftime(hm, sizeof(hm), "%H:%M", &t);
      lv_label_set_text(lbl_clock, hm);
    }
  }

  // PC verbunden/getrennt, MotoGP-Wochenende beginnt/endet, PC-Name: Navigation anpassen.
  // Der gespeicherte Modus bleibt erhalten - kommt der PC zurueck, erscheint wieder der zuletzt gewaehlte Tab.
  static bool lastPc = false;
  static uint32_t lastGpCheck = 0, lastGpVer = UINT32_MAX;
  static String lastPcName;
  bool pc = pclink_connected();
  static uint32_t lastHomeVer = 0;
  home_update(shown_mode() == MODE_HOME && act == scr_main);
  bool navDirty = pc != lastPc || pclink_pc_name() != lastPcName || home_version() != lastHomeVer;
  lastHomeVer = home_version();
  if (millis() - lastGpCheck > 60000 || motogp_version() != lastGpVer || !lastGpCheck) {
    lastGpCheck = millis();
    lastGpVer = motogp_version();
    bool rel = motogp_relevant();
    if (rel != gp_relevant) {
      gp_relevant = rel;
      navDirty = true;
      Serial.printf("MotoGP-Tab %s\n", rel ? "eingeblendet" : "ausgeblendet");
    }
  }
  if (navDirty) {
    if (pc != lastPc) Serial.printf("Modus: %s\n", pc ? "PC verbunden" : "eigenstaendig (nur Strom)");
    lastPc = pc;
    lastPcName = pclink_pc_name();
    apply_mode();
  }

  // Kopfzeile ohne Musik. Claude-Modus: "Claude  4.472.782.685  +1.234" (das Plus blendet aus wie bei "Tokens heute")
  int sm = shown_mode();
  String tot = sm == MODE_CLAUDE ? clui_total_text() : String("");
  if (tot.length()) {
    set_text(lbl_tok, tot);
    lv_obj_remove_flag(lbl_tok, LV_OBJ_FLAG_HIDDEN);
    lv_obj_align_to(lbl_tok, lbl_title, LV_ALIGN_OUT_RIGHT_MID, 10, 0);
    lv_obj_remove_flag(lbl_tokd, LV_OBJ_FLAG_HIDDEN);
    lv_obj_align_to(lbl_tokd, lbl_tok, LV_ALIGN_OUT_RIGHT_MID, 8, 0);
    uint64_t d = clui_total_delta_take();
    if (d) {
      set_text(lbl_tokd, "+" + clui_grouped(d));
      lv_anim_t f;
      lv_anim_init(&f);
      lv_anim_set_var(&f, lbl_tokd);
      lv_anim_set_values(&f, LV_OPA_COVER, LV_OPA_TRANSP);
      lv_anim_set_delay(&f, 900);
      lv_anim_set_duration(&f, 1200);
      lv_anim_set_exec_cb(&f, [](void *o, int32_t v) { lv_obj_set_style_opa((lv_obj_t *)o, v, 0); });
      lv_obj_set_style_opa(lbl_tokd, LV_OPA_COVER, 0);
      lv_anim_start(&f);
    }
  } else {
    lv_obj_add_flag(lbl_tok, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(lbl_tokd, LV_OBJ_FLAG_HIDDEN);
  }

  keysui_update();   // auch verdeckt: offene Rueckfrage schliessen, wenn der PC weg ist
  if (act == scr_main) {
    if (sm == MODE_FOOTBALL) fbui_update();
    else if (sm == MODE_MOTOGP) gpui_update();
    else if (sm == MODE_PC) pcui_update();
    else if (sm == MODE_CLAUDE) clui_update();
  }

  // Claude wartet auf Genehmigung: Navigationsknopf orange umranden, solange der Tab nicht offen ist
  bool wait = clui_waiting() && sm != MODE_CLAUDE;
  lv_obj_set_style_border_width(mode_btn[MODE_CLAUDE], wait ? 2 : 0, 0);
  lv_obj_set_style_border_color(mode_btn[MODE_CLAUDE], COL_WARN, 0);

  // WLAN-Symbol
  static NetState lastNs = (NetState)-1;
  if (ns != lastNs) {
    lastNs = ns;
    lv_obj_set_style_text_color(lbl_wifi, ns == NET_ONLINE ? COL_TEXT : ns == NET_OFFLINE ? COL_ERR : COL_WARN, 0);
  }

  // Einstellungen: Geraeteinfo
  if (act == scr_settings) {
    String info;
    if (ns == NET_ONLINE) {
      info = "WLAN: " + net_ssid() + "  (" + net_rssi() + " dBm)\n" +
             "Einstellungen im Browser:  http://" HOSTNAME ".local\n" +
             "oder  http://" + net_ip();
    } else {
      uint32_t retry = net_retry_in();
      info = ns == NET_OFFLINE && retry
                 ? "WLAN „" + net_saved_ssid() + "“ nicht erreichbar – neuer Versuch in " +
                       String((retry + 59) / 60) + " min.\n"
                       "Anderes WLAN einrichten: WLAN-Symbol oben antippen"
             : ns == NET_OFFLINE ? String("WLAN-Verbindung getrennt – verbinde neu …")
             : ns == NET_PORTAL  ? String("Hotspot „" AP_NAME "“ ist an – damit verbinden und WLAN wählen")
                                 : String("Verbinde mit WLAN …");
    }
    info += "\nZeitzone: " + cfg.tzName;
    set_text(lbl_info, info);
  }
}


bool ui_show_tab(const char *key) {
  for (int m = 0; m < MODE_N; m++) {
    if (strcmp(key, MODE_KEY[m])) continue;
    if (!mode_available(m)) return false;
    ui_show_mode(m);
    return true;
  }
  return false;
}
