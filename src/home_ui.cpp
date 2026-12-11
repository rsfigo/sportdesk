#include "home_ui.h"
#include "ui.h"
#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include <mbedtls/base64.h>
#include <algorithm>
#include <map>
#include <time.h>
#include <vector>
#include "claude_ui.h"
#include "fonts.h"
#include "football.h"
#include "keys_ui.h"
#include "lay/lay_data.h"
#include "lay/lay_engine.h"
#include "lay/lay_theme.h"
#include "motogp.h"
#include "net.h"
#include "pclink.h"
#include "store.h"

static lv_obj_t *cont = nullptr, *scr = nullptr, *full = nullptr;
static String curLayout;            // Datei des angezeigten Layouts
static String curCtx;
static bool isFull = false;
static uint32_t ver = 1;
static std::vector<String> tabs;
static void (*exitFn)() = nullptr;
static bool needReload = true, needProfile = true;

// ---------- Host fuer die Engine ----------
struct FontBlob { uint8_t *data; size_t len; };
static std::map<String, FontBlob> fontCache;

static bool fontData(const char *name, const void **data, size_t *len) {
  auto it = fontCache.find(name);
  if (it == fontCache.end()) {
    String path = String("/fonts/") + name + ".ttf";
    size_t n = 0;
    uint8_t *d = store_read_bin(path.c_str(), n);
    it = fontCache.emplace(name, FontBlob{d, n}).first;
  }
  if (!it->second.data) return false;
  *data = it->second.data;
  *len = it->second.len;
  return true;
}

static void flushFonts() {
  lay_clear();   // Schriften werden gleich freigegeben, Objekte duerfen sie nicht mehr nutzen
  lay_fonts_flush();
  for (auto &kv : fontCache) if (kv.second.data) heap_caps_free(kv.second.data);
  fontCache.clear();
}

static const void *image(uint32_t id) { return pclink_image(id); }

static void action(const char *kind, const char *arg) {
  if (!strcmp(kind, "media")) pclink_send_cmd(arg);
  else if (!strcmp(kind, "sc")) {
    JsonDocument d;
    d["t"] = "sc_run";
    d["id"] = arg;
    String s;
    serializeJson(d, s);
    pclink_send_json(s);
  }
}

static int64_t nowS() { return time_valid() ? (int64_t)time(nullptr) : 0; }

// ---------- Profile: welches Layout fuer welche Lage ----------
// /lay/profiles.json: {"schema":1,"map":{"standalone":"L_x","pc:MacBook":"L_y","os:win":"L_z","pc":"L_w"},
//                      "tabs":{"standalone":["home","football","motogp"],"pc":[...]}}
static String context() {
  if (!pclink_connected()) return "standalone";
  return "pc:" + pclink_pc_name();
}

static void loadProfile() {
  String js, ctx = context();
  String want;
  std::vector<String> newTabs;
  if (store_read("/lay/profiles.json", js)) {
    JsonDocument d;
    if (!deserializeJson(d, js)) {
      JsonObjectConst map = d["map"];
      std::vector<String> keys;
      if (pclink_connected()) {
        keys.push_back("pc:" + pclink_pc_name());
        keys.push_back("os:" + pclink_pc_os());
        keys.push_back("pc");
      }
      keys.push_back("standalone");
      for (auto &k : keys) {
        JsonVariantConst e = map[k.c_str()];
        const char *id = e.is<const char *>() ? e.as<const char *>() : (e["id"] | "");
        if (*id && !want.length()) want = id;
      }
      JsonObjectConst tb = d["tabs"];
      JsonArrayConst ta;
      for (auto &k : keys) {   // leere Liste = wie der naechst allgemeinere Eintrag
        JsonArrayConst a = tb[k.c_str()];
        if (!a.isNull() && a.size()) { ta = a; break; }
      }
      for (JsonVariantConst v : ta) newTabs.push_back(v.as<const char *>());
    }
  }
  String file = want.length() ? "/lay/" + want + ".json" : "";
  if (file.length() && !store_exists(file.c_str())) {
    Serial.printf("Layout %s fehlt im Speicher\n", file.c_str());
    file = "";
  }
  bool tabsChanged = newTabs.size() != tabs.size();
  for (size_t i = 0; !tabsChanged && i < tabs.size(); i++) tabsChanged = tabs[i] != newTabs[i];
  if (tabsChanged) { tabs = newTabs; ver++; }
  if (file != curLayout || ctx != curCtx) {
    curLayout = file;
    curCtx = ctx;
    needReload = true;
  }
}

static void loadLayout() {
  needReload = false;
  if (!curLayout.length()) {
    if (lay_loaded()) { lay_clear(); ver++; }
    isFull = false;
    return;
  }
  String js;
  if (!store_read(curLayout.c_str(), js)) return;
  bool wantFull = js.indexOf("\"area\":\"full\"") >= 0;
  lv_obj_t *parent = wantFull ? full : cont;
  if (wantFull != isFull) lay_clear();   // Elternobjekt wechselt
  std::string err;
  uint32_t t0 = millis();
  if (!lay_load(parent, js.c_str(), js.length(), &err)) {
    Serial.printf("Layout %s fehlerhaft: %s\n", curLayout.c_str(), err.c_str());
    return;
  }
  isFull = wantFull;
  ver++;
  Serial.printf("Layout %s geladen (%d Widgets, %lu ms)%s%s\n", curLayout.c_str(), lay_widget_count(),
                (unsigned long)(millis() - t0), err.empty() ? "" : " - ", err.c_str());
  // zuletzt genutztes Theme merken: beim naechsten Start sind auch die anderen Tabs gleich richtig gefaerbt
  JsonDocument d;
  if (!deserializeJson(d, js) && !d["themeData"].isNull()) {
    String th;
    serializeJson(d["themeData"], th);
    String old;
    if (!store_read("/lay/theme.json", old) || old != th) store_write("/lay/theme.json", th);
  }
}

static void onStoreChange(const char *path) {
  String p = path;
  if (p.startsWith("/fonts/")) { flushFonts(); needReload = true; }
  else if (p == "/lay/profiles.json") needProfile = true;
  else if (p == curLayout) needReload = true;
  else if (p.startsWith("/lay/")) needProfile = true;   // neues Layout koennte jetzt gelten
}

// ---------- Screenshot fuer den Editor: {"t":"shot"} -> {"t":"shot","w","h","i","n","d"} (RGB565, base64) ----------
static void onShot(JsonObjectConst) {
  lv_obj_t *s = lv_screen_active();
  lv_draw_buf_t *b = lv_snapshot_take(s, LV_COLOR_FORMAT_RGB565);
  if (!b) { pclink_send_json("{\"t\":\"shot\",\"err\":\"kein Speicher\"}"); return; }
  int w = b->header.w, h = b->header.h, stride = b->header.stride;
  const int ROWS = 4;   // 4 Zeilen = 3840 Bytes je Nachricht
  int n = (h + ROWS - 1) / ROWS;
  static char out[5200];
  static uint8_t raw[480 * 2 * ROWS];
  for (int i = 0; i < n; i++) {
    int r0 = i * ROWS, rows = h - r0 < ROWS ? h - r0 : ROWS;
    for (int r = 0; r < rows; r++) memcpy(raw + r * w * 2, b->data + (r0 + r) * stride, w * 2);
    size_t ol = 0;
    mbedtls_base64_encode((unsigned char *)out, sizeof out, &ol, raw, rows * w * 2);
    out[ol] = 0;
    Serial.printf("#J{\"t\":\"shot\",\"w\":%d,\"h\":%d,\"i\":%d,\"n\":%d,\"d\":\"%s\"}\n", w, h, i, n, out);
  }
  lv_draw_buf_destroy(b);
}

// ---------- Daten fuer die Editor-Vorschau: {"t":"ldump"} -> {"t":"ldump","v":{key:[typ,num,num2,text,text2,img,[verlauf]]}} ----------
static void dumpOne(const std::string &k, const LayVal &v, void *ctx) {
  JsonObject o = *(JsonObject *)ctx;
  JsonArray a = o[k.c_str()].to<JsonArray>();
  a.add(v.type);
  a.add(v.num);
  a.add(v.num2);
  a.add(v.text.c_str());
  a.add(v.text2.c_str());
  a.add(v.img);
  if (!v.series.empty()) {
    JsonArray s = a.add<JsonArray>();
    for (float f : v.series) s.add(f);
  }
}

static void onDump(JsonObjectConst) {
  JsonDocument d;
  d["t"] = "ldump";
  d["now"] = (long long)nowS();
  JsonObject o = d["v"].to<JsonObject>();
  lay_each(dumpOne, &o);
  String s;
  serializeJson(d, s);
  pclink_send_json(s);
}

// ---------- Datenquellen ----------
static void feedPc() {
  static uint32_t seenVer = 0;
  static bool had = false;
  bool conn = pclink_connected();
  lay_set_bool("sys.pc", conn, conn ? std::string(pclink_pc_name().c_str()) : std::string("Kein PC"));
  if (!conn) {
    if (had) { lay_unset_prefix("pc."); lay_unset_prefix("media."); }
    had = false;
    return;
  }
  had = true;
  uint32_t v = pclink_version();
  const PcMedia &m = pclink_media();
  // Fortschritt laeuft auch ohne neue Nachricht weiter
  if (m.active && m.durMs) lay_set_pct("media.progress", m.posNow() * 100.0 / m.durMs);
  if (v == seenVer) return;
  seenVer = v;
  const PcSys &s = pclink_sys();
  if (s.valid) {
    auto pct = [](const char *k, float val, const std::string &t2 = "") {
      if (val >= 0) lay_set_pct(k, val, t2); else lay_unset(k);
    };
    pct("pc.cpu", s.cpu, s.cpuName.c_str());
    pct("pc.gpu", s.gpu, s.gpuName.c_str());
    if (s.cpuTemp >= 0) lay_set_num("pc.cpu_temp", s.cpuTemp, lay_fmt(s.cpuTemp, 0) + " °C"); else lay_unset("pc.cpu_temp");
    if (s.gpuTemp >= 0) lay_set_num("pc.gpu_temp", s.gpuTemp, lay_fmt(s.gpuTemp, 0) + " °C"); else lay_unset("pc.gpu_temp");
    if (s.ramTotal > 0)
      lay_set_pct("pc.ram", s.ramUsed * 100 / s.ramTotal, lay_fmt(s.ramUsed, 1) + " / " + lay_fmt(s.ramTotal, 0) + " GB");
    if (s.vramTotal > 0)
      lay_set_pct("pc.vram", s.vramUsed * 100 / s.vramTotal,
                  lay_fmt(s.vramUsed / 1024, 1) + " / " + lay_fmt(s.vramTotal / 1024, 0) + " GB");
    else lay_unset("pc.vram");
    for (size_t i = 0; i < 4; i++) {
      std::string k = "pc.disk" + std::to_string(i);
      if (i < s.disks.size() && s.disks[i].totalGb > 0) {
        const PcDisk &d = s.disks[i];
        lay_set_pct(k.c_str(), d.usedGb * 100 / d.totalGb,
                    std::string(d.name.c_str()) + "  " + lay_fmt(d.usedGb, 0) + " / " + lay_fmt(d.totalGb, 0) + " GB");
      } else lay_unset(k.c_str());
    }
    lay_set_num("pc.net_down", s.down, lay_rate(s.down));
    lay_set_num("pc.net_up", s.up, lay_rate(s.up));
    lay_set_text("pc.uptime", lay_duration(s.uptimeS), "");
    lay_set_text("pc.window", s.window.c_str(), s.process.c_str());
    if (s.internet >= 0) lay_set_bool("pc.online", s.internet == 1, s.internet ? "Online" : "Offline");
    else lay_unset("pc.online");
  }
  if (m.active) {
    lay_set_text("media.title", m.title.c_str(), m.artist.c_str());
    lay_set_bool("media.playing", m.playing);
    if (m.coverId) lay_set_image("media.cover", m.coverId); else lay_unset("media.cover");
  } else {
    lay_unset_prefix("media.");
  }
}

static void feedNetSeries() {
  // Download/Upload als Verlauf (letzte 30 Werte) - gleiche Schluessel, Verlauf im series-Feld
  static uint32_t seen = 0;
  const PcSys &s = pclink_sys();
  if (!pclink_connected() || !s.valid || s.at == seen) return;
  seen = s.at;
  // Verlauf unter eigenem Schluessel ("<schluessel>.hist"), die Engine holt ihn fuer die Grafik dazu
  lay_set_series("pc.net_down.hist", s.netHist, 30, lay_rate(s.down));
  lay_set_series("pc.net_up.hist", s.netHistUp, 30, lay_rate(s.up));
}

static void feedSys() {
  NetState ns = net_state();
  lay_set_bool("sys.wifi", ns == NET_ONLINE, ns == NET_ONLINE ? std::string(net_ssid().c_str()) : std::string("Kein WLAN"));
}

static void feedFootball() {
  static uint32_t seen = UINT32_MAX;
  static uint32_t lastMin = 0;
  if (football_version() == seen && millis() - lastMin < 60000) return;
  seen = football_version();
  lastMin = millis();
  std::vector<Match> all;
  String status;
  football_snapshot(all, status);
  if (all.empty()) { lay_unset_prefix("fb."); return; }
  time_t now = time(nullptr);
  // Auswahl: live+angeheftet > live+Lieblingsteam > angeheftet > naechstes Spiel eines Lieblingsteams > irgendein Live-Spiel
  const Match *best = nullptr;
  int bestScore = -1;
  for (auto &m : all) {
    bool pin = football_is_pinned(m.id), fav = football_is_favorite(m.homeId) || football_is_favorite(m.awayId);
    bool live = m.state == MS_LIVE;
    int sc = live && pin ? 50 : live && fav ? 40 : pin ? 30 : (fav && m.state == MS_PRE) ? 20 : live ? 10 : -1;
    if (sc < 0) continue;
    if (sc > bestScore || (sc == bestScore && best && m.kickoff < best->kickoff && m.kickoff > now - 3 * 3600)) {
      best = &m;
      bestScore = sc;
    }
  }
  if (best) {
    lay_set_num("fb.match.live", best->state == MS_LIVE);
    lay_set_text("fb.match.status", status_text_de(*best).c_str(), LEAGUES[best->league].tag);
    lay_set_text("fb.match.teams", best->home.c_str(), best->away.c_str());
    lay_set_num("fb.match", best->homeScore, "", "", best->awayScore);
  } else {
    lay_unset("fb.match");
  }
  // naechste Spiele (nicht beendet), nach Anstoss
  std::vector<const Match *> next;
  for (auto &m : all) if (m.state != MS_POST) next.push_back(&m);
  std::sort(next.begin(), next.end(), [](const Match *a, const Match *b) { return a->kickoff < b->kickoff; });
  std::string lines;
  for (size_t i = 0; i < next.size() && i < 8; i++) {
    const Match &m = *next[i];
    String st = status_text_de(m);
    lines += std::string(st.c_str()) + "  " + m.home.c_str() + " – " + m.away.c_str() + "\n";
  }
  lay_set_text("fb.next", lines);
}

static void feedGp() {
  static uint32_t seen = UINT32_MAX;
  static uint32_t lastAt = 0;
  if (motogp_version() == seen && millis() - lastAt < 60000) return;
  seen = motogp_version();
  lastAt = millis();
  GpData d;
  motogp_snapshot(d);
  time_t now = time(nullptr);
  const GpEvent *ev = nullptr;
  for (auto &e : d.calendar) if (!e.finished && e.end > now) { ev = &e; break; }
  if (!ev) { lay_unset("gp.next"); return; }
  // naechste Session (sonst Beginn des Wochenendes)
  time_t at = ev->start;
  String sess;
  for (auto &s : ev->sessions) if (s.end > now) { at = s.start; sess = gp_session_name_de(s.code); break; }
  std::string sub = std::string(ev->circuit.c_str());
  if (sess.length()) sub = std::string(sess.c_str()) + "  ·  " + sub;
  lay_set_num("gp.next", (double)at, ev->title.c_str(), sub, d.live.active ? 1 : 0);
}

// ---------- oeffentlich ----------
void home_begin() {
  store_begin();
  String th;
  if (store_read("/lay/theme.json", th)) {
    LayTheme t;
    if (lay_theme_from_json(th.c_str(), th.length(), t)) g_theme = t;   // vor dem Aufbau: alles gleich richtig
  }
  LayHost h;
  h.font_data = fontData;
  h.image = image;
  h.action = action;
  h.now = nowS;
  h.builtin14 = F14;
  h.builtin18 = F18;
  h.builtin24 = F24;
  lay_init(h);
  store_on_change(onStoreChange);
  pclink_on("shot", onShot);
  pclink_on("ldump", onDump);
  // Profil/Layout neu laden (z.B. nachdem der PC alle Dateien uebertragen hat)
  pclink_on("lreload", [](JsonObjectConst) { needProfile = true; needReload = true; });
  // Editor: {"t":"show","tab":"home"} - Tab zeigen (z.B. zum Vergleich mit der Vorschau)
  pclink_on("show", [](JsonObjectConst m) { ui_show_tab(m["tab"] | ""); });
}

void home_create(lv_obj_t *content, lv_obj_t *screen) {
  cont = content;
  scr = screen;
  full = lv_obj_create(screen);
  lv_obj_set_size(full, lv_pct(100), lv_pct(100));
  lv_obj_set_pos(full, 0, 0);
  lv_obj_set_style_bg_color(full, g_theme.bg, 0);
  lv_obj_set_style_bg_opa(full, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(full, 0, 0);
  lv_obj_set_style_radius(full, 0, 0);
  lv_obj_set_style_pad_all(full, 0, 0);
  lv_obj_remove_flag(full, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(full, LV_OBJ_FLAG_HIDDEN);
  // Vollbild verlassen: lange druecken
  lv_obj_add_event_cb(full, [](lv_event_t *) { if (exitFn) exitFn(); }, LV_EVENT_LONG_PRESSED, nullptr);
}

void home_update(bool visible) {
  static uint32_t lastFeed = 0;
  if (millis() - lastFeed >= 250) {
    lastFeed = millis();
    feedPc();
    feedNetSeries();
    feedSys();
    feedFootball();
    feedGp();
    clui_feed_layout();
    keysui_feed_layout();
  }
  static String lastCtx;
  String ctx = context();
  if (ctx != lastCtx) { lastCtx = ctx; needProfile = true; }
  if (needProfile) { needProfile = false; loadProfile(); }
  if (needReload) loadLayout();
  if (full) {
    bool showFull = visible && isFull && lay_loaded();
    if (showFull == lv_obj_has_flag(full, LV_OBJ_FLAG_HIDDEN)) {
      if (showFull) { lv_obj_remove_flag(full, LV_OBJ_FLAG_HIDDEN); lv_obj_move_foreground(full); }
      else lv_obj_add_flag(full, LV_OBJ_FLAG_HIDDEN);
    }
  }
  if (visible) lay_tick();
}

bool home_available() { return lay_loaded(); }
bool home_fullscreen() { return isFull && lay_loaded(); }
const std::vector<String> &home_tabs() { return tabs; }
uint32_t home_version() { return ver; }
void home_set_exit(void (*fn)()) { exitFn = fn; }
