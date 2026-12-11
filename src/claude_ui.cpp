// Claude-Ansicht: Daten kommen vom PC-Begleitprogramm (tools/pclink/claude.py) als Nachricht "cl".
// Sessions mit Status aus den Claude-Code-Hooks, Agents, Token-Verbrauch aus den Session-Protokollen.
#include "claude_ui.h"
#include <Arduino.h>
#include <vector>
#include "pclink.h"
#include "fonts.h"
#include "icons.h"
#include "theme.h"
#include "board_pins.h"

struct ClAgent { String desc; bool running; uint32_t tokens; };
struct ClLimit { bool have = false; float pct = 0; int32_t resetS = -1; };   // resetS: Sekunden ab Empfang
struct ClSession {
  String name, project, state, detail;
  int32_t age;        // Sekunden seit letzter Aenderung beim Empfang, -1 = unbekannt
  uint32_t tokens;
  std::vector<ClAgent> agents;
};

static struct {
  bool valid = false, hooks = false;
  uint32_t tok = 0, in = 0, out = 0, cw = 0, cr = 0, req = 0, tok5 = 0;
  String rlState = "none";   // "ok" | "none" (Statuszeile fehlt) | "nosub" (keine Abo-Limits gemeldet)
  ClLimit h5, d7;
  int32_t rlAge = 0;
  uint32_t rlAt = 0;         // millis() beim Empfang der Limits
  String sessSig;            // aendert sich nur, wenn sich an den Sessions etwas aendert
  uint64_t all = 0;   // Gesamt seit Beginn der Protokolle (passt nicht in 32 Bit)
  std::vector<ClSession> sessions;
  uint32_t at = 0;    // millis() beim Empfang
  uint32_t ver = 0;
} cl;

static lv_obj_t *page, *list;
static lv_obj_t *cntLbl, *cntDelta, *cntSub;          // Live-Zaehler
static lv_obj_t *limBar[2], *limPct[2], *limReset[2], *limInfo, *limBox[2], *limAge;
static uint64_t cntShown = 0, cntFrom = 0, cntTo = 0;
static bool cntInit = false;
static String shownSessSig;
static uint32_t shownVer = UINT32_MAX;
static uint32_t lastAgeRefresh = 0;

// ---------- Empfang ----------
static void onClaude(JsonObjectConst m) {
  cl.valid = true;
  cl.hooks = (m["hk"] | 0) == 1;
  JsonObjectConst u = m["u"];
  cl.tok = u["tok"] | 0;
  cl.in = u["in"] | 0;
  cl.out = u["out"] | 0;
  cl.cw = u["cw"] | 0;
  cl.cr = u["cr"] | 0;
  cl.req = u["req"] | 0;
  cl.tok5 = u["tok5"] | 0;
  cl.all = u["all"] | (uint64_t)0;
  JsonObjectConst rl = m["rl"];
  cl.rlState = rl["st"] | "none";
  cl.rlAge = rl["age"] | 0;
  cl.rlAt = millis();
  ClLimit *lims[2] = {&cl.h5, &cl.d7};
  const char *keys[2] = {"h5", "d7"};
  for (int i = 0; i < 2; i++) {
    JsonArrayConst a = rl[keys[i]];
    lims[i]->have = !a.isNull();
    lims[i]->pct = a[0] | 0.0f;
    lims[i]->resetS = a[1] | -1;
  }
  String sig;
  cl.sessions.clear();
  for (JsonObjectConst s : m["s"].as<JsonArrayConst>()) {
    ClSession x;
    x.name = s["n"] | "";
    x.project = s["p"] | "";
    x.state = s["st"] | "?";
    x.detail = s["d"] | "";
    x.age = s["a"] | -1;
    x.tokens = s["tk"] | 0;
    for (JsonArrayConst a : s["ag"].as<JsonArrayConst>()) {
      x.agents.push_back({a[0] | "", strcmp(a[1] | "", "run") == 0, a[2] | 0u});
      sig += String(a[0] | "") + (a[1] | "") + (a[2] | 0u) + "|";
    }
    sig += x.name + x.state + x.detail + x.tokens + "#";
    cl.sessions.push_back(x);
  }
  cl.sessSig = sig;
  cl.at = millis();
  cl.ver++;
}

// ---------- Helfer ----------
static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *f, lv_color_t c, const String &text) {
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, c, 0);
  lv_label_set_text(l, tr(text).c_str());
  return l;
}

static String tokens(uint32_t n) {   // 8,4 Mio. / 51 Tsd. / 950
  char b[24];
  if (n >= 1000000) snprintf(b, sizeof(b), "%.1f Mio.", n / 1e6);
  else if (n >= 10000) snprintf(b, sizeof(b), "%u Tsd.", (unsigned)((n + 500) / 1000));
  else if (n >= 1000) snprintf(b, sizeof(b), "%.1f Tsd.", n / 1e3);
  else snprintf(b, sizeof(b), "%u", (unsigned)n);
  for (char *p = b; *p; p++) if (*p == '.' && p[1] >= '0' && p[1] <= '9') *p = ',';
  return b;
}

static String ago(int32_t s) {
  if (s < 0) return "";
  if (s < 60) return "jetzt";
  if (s < 3600) return "vor " + String(s / 60) + " min";
  return "vor " + String(s / 3600) + " h";
}

static void stateStyle(const String &st, const char *&text, lv_color_t &col) {
  if (st == "run") { text = "Läuft"; col = COL_LIVE; }
  else if (st == "wait") { text = "Wartet"; col = COL_WARN; }
  else if (st == "done") { text = "Fertig"; col = COL_PC; }
  else if (st == "idle") { text = "Bereit"; col = COL_DIM; }
  else if (st == "err") { text = "Fehler"; col = COL_ERR; }
  else if (st == "end") { text = "Beendet"; col = COL_DIM; }
  else { text = "Aktiv"; col = COL_DIM; }   // nur aus dem Protokoll bekannt, ohne Hooks
}

// Ziffern mit Tausenderpunkten: 48.560.979 (FNUM kennt nur Ziffern und ".:+-/")
static String grouped(uint64_t n) {
  char raw[24];
  snprintf(raw, sizeof(raw), "%llu", (unsigned long long)n);
  String out;
  int len = strlen(raw);
  for (int i = 0; i < len; i++) {
    if (i && (len - i) % 3 == 0) out += '.';
    out += raw[i];
  }
  return out;
}

static String duration(int32_t s) {   // "2 h 14 min" / "3 T 4 h" / "12 min"
  if (s < 0) return "";
  if (s >= 86400) return String(s / 86400) + " T " + String((s % 86400) / 3600) + " h";
  if (s >= 3600) return String(s / 3600) + " h " + String((s % 3600) / 60) + " min";
  return String(max(1, (int)(s / 60))) + " min";
}

// ---------- Live-Zaehler ----------
// Zaehlt von der angezeigten zur neuen, echten Zahl hoch (ease-out, 700 ms). Zwischenwerte sind nur
// der Uebergang der Anzeige - jede Endzahl kommt so vom PC (Session-Protokolle).
static void cntText(uint64_t v) {
  // ab 100 Mio. (11 Zeichen) passt die grosse Ziffernschrift nicht mehr in die Karte
  const lv_font_t *f = v >= 100000000ULL ? F24 : FNUM;
  if (lv_obj_get_style_text_font(cntLbl, LV_PART_MAIN) != f) lv_obj_set_style_text_font(cntLbl, f, 0);
  lv_label_set_text(cntLbl, grouped(v).c_str());
}

static void cntExec(void *, int32_t v) {
  cntShown = cntFrom + (uint64_t)((double)(cntTo - cntFrom) * v / 1024.0);
  cntText(cntShown);
}

static void deltaFade(void *obj, int32_t v) { lv_obj_set_style_opa((lv_obj_t *)obj, v, 0); }

static void setCounter(uint64_t value) {
  if (!cntInit || value < cntShown) {   // erster Wert oder neuer Tag: ohne Animation
    cntInit = true;
    cntShown = cntTo = value;
    lv_anim_delete(cntLbl, nullptr);
    cntText(value);
    return;
  }
  if (value == cntTo) return;
  uint64_t delta = value - cntTo;
  cntFrom = cntShown;
  cntTo = value;
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, cntLbl);
  lv_anim_set_values(&a, 0, 1024);
  lv_anim_set_duration(&a, 700);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_set_custom_exec_cb(&a, [](lv_anim_t *an, int32_t v) { cntExec(nullptr, v); });
  lv_anim_start(&a);

  // dezente Hervorhebung: "+1.234" erscheint und blendet aus
  lv_label_set_text(cntDelta, ("+" + grouped(delta)).c_str());
  lv_anim_t f;
  lv_anim_init(&f);
  lv_anim_set_var(&f, cntDelta);
  lv_anim_set_values(&f, LV_OPA_COVER, LV_OPA_TRANSP);
  lv_anim_set_delay(&f, 900);
  lv_anim_set_duration(&f, 1200);
  lv_anim_set_exec_cb(&f, deltaFade);
  lv_obj_set_style_opa(cntDelta, LV_OPA_COVER, 0);
  lv_anim_start(&f);
}

static lv_obj_t *card(lv_obj_t *parent, int w, int h) {
  lv_obj_t *c = lv_obj_create(parent);
  lv_obj_set_size(c, w, h);
  lv_obj_set_style_bg_color(c, COL_PANEL, 0);
  lv_obj_set_style_border_width(c, 0, 0);
  lv_obj_set_style_radius(c, 10, 0);
  lv_obj_set_style_pad_all(c, 0, 0);
  lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
  return c;
}

static lv_obj_t *row(lv_obj_t *parent, int h) {
  lv_obj_t *r = lv_obj_create(parent);
  lv_obj_set_size(r, lv_pct(100), h);
  lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(r, 0, 0);
  lv_obj_set_style_pad_all(r, 0, 0);
  lv_obj_set_style_pad_column(r, 6, 0);
  lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
  lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(r, LV_OBJ_FLAG_CLICKABLE);
  return r;
}

void clui_create(lv_obj_t *parent) {
  pclink_on("cl", onClaude);

  page = lv_obj_create(parent);
  lv_obj_set_size(page, LCD_W, LCD_H - TOP_H - NAV_H);
  lv_obj_set_style_bg_opa(page, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(page, 0, 0);
  lv_obj_set_style_radius(page, 0, 0);
  lv_obj_set_style_pad_hor(page, 6, 0);
  lv_obj_set_style_pad_ver(page, 4, 0);
  lv_obj_set_style_pad_row(page, 6, 0);
  lv_obj_set_flex_flow(page, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_scroll_dir(page, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(page, LV_SCROLLBAR_MODE_ACTIVE);

  const int W = LCD_W - 12, CW = (W - 6) / 2;
  lv_obj_t *r1 = row(page, 100);

  // links: Live-Zaehler "Tokens heute"
  lv_obj_t *c = card(r1, CW, 100);
  lv_obj_t *cap = label(c, F14, COL_DIM, "TOKENS HEUTE");
  lv_obj_set_pos(cap, 10, 6);
  cntLbl = label(c, FNUM, COL_CLAUDE, "–");
  lv_obj_set_pos(cntLbl, 10, 24);
  cntDelta = label(c, F14, COL_LIVE, "");
  lv_obj_align(cntDelta, LV_ALIGN_TOP_RIGHT, -10, 6);
  lv_obj_set_style_opa(cntDelta, LV_OPA_TRANSP, 0);
  cntSub = label(c, F14, COL_DIM, "");
  lv_obj_set_width(cntSub, CW - 20);
  lv_label_set_long_mode(cntSub, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_pos(cntSub, 10, 76);

  // rechts: Abo-Limits
  lv_obj_t *lc = card(r1, CW, 100);
  static const char *LT[2] = {"5 h", "Woche"};
  for (int i = 0; i < 2; i++) {
    lv_obj_t *b = lv_obj_create(lc);
    limBox[i] = b;
    lv_obj_set_size(b, CW - 20, 34);
    lv_obj_set_pos(b, 10, 6 + i * 38);
    lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *t = label(b, F14, COL_DIM, LT[i]);
    lv_obj_set_pos(t, 0, 0);
    limPct[i] = label(b, F14, COL_TEXT, "");
    lv_obj_set_pos(limPct[i], 52, 0);
    limReset[i] = label(b, F14, COL_DIM, "");
    lv_obj_align(limReset[i], LV_ALIGN_TOP_RIGHT, 0, 0);
    limBar[i] = lv_bar_create(b);
    lv_obj_set_size(limBar[i], CW - 20, 8);
    lv_obj_set_pos(limBar[i], 0, 22);
    lv_bar_set_range(limBar[i], 0, 1000);
    lv_obj_set_style_bg_color(limBar[i], COL_PANEL3, LV_PART_MAIN);
    lv_obj_set_style_radius(limBar[i], 4, LV_PART_MAIN);
    lv_obj_set_style_radius(limBar[i], 4, LV_PART_INDICATOR);
    lv_obj_set_style_anim_duration(limBar[i], 800, LV_PART_MAIN);
  }
  limAge = label(lc, F14, COL_DIM, "");
  lv_obj_set_size(limAge, CW - 20, 18);   // eine Zeile, sonst ragt der Text aus der Karte
  lv_label_set_long_mode(limAge, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_pos(limAge, 10, 78);
  lv_obj_add_flag(limAge, LV_OBJ_FLAG_HIDDEN);
  limInfo = label(lc, F14, COL_DIM, "");
  lv_obj_set_width(limInfo, CW - 20);
  lv_label_set_long_mode(limInfo, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_pos(limInfo, 10, 8);

  list = lv_obj_create(page);
  lv_obj_set_size(list, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(list, 0, 0);
  lv_obj_set_style_radius(list, 0, 0);
  lv_obj_set_style_pad_all(list, 0, 0);
  lv_obj_set_style_pad_row(list, 4, 0);
  lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
  lv_obj_remove_flag(list, LV_OBJ_FLAG_SCROLLABLE);
}

static void updateLimits() {
  bool ok = cl.rlState == "ok";
  int32_t since = (int32_t)((millis() - cl.rlAt) / 1000);
  ClLimit *lims[2] = {&cl.h5, &cl.d7};
  for (int i = 0; i < 2; i++) {
    ClLimit &L = *lims[i];
    bool show = ok && L.have;
    if (!show) { lv_obj_add_flag(limBox[i], LV_OBJ_FLAG_HIDDEN); continue; }
    lv_obj_remove_flag(limBox[i], LV_OBJ_FLAG_HIDDEN);
    int32_t left = L.resetS >= 0 ? L.resetS - since : -1;
    if (L.resetS >= 0 && left <= 0) {   // Fenster vorbei: neuer Wert kommt mit der naechsten Antwort
      lv_label_set_text(limPct[i], "");
      lv_label_set_text(limReset[i], tr("zurückgesetzt").c_str());
      lv_bar_set_value(limBar[i], 0, LV_ANIM_ON);
      continue;
    }
    char b[24];
    snprintf(b, sizeof(b), "%d %%", (int)lroundf(L.pct));
    // Werte stammen aus der letzten Claude-Code-Sitzung im Terminal: ab 10 min Alter dazuschreiben
    lv_label_set_text(limPct[i], b);
    lv_label_set_text(limReset[i], left >= 0 ? tr("Reset " + duration(left)).c_str() : "");
    lv_color_t col = L.pct < 60 ? COL_LIVE : L.pct < 85 ? COL_WARN : COL_ERR;
    lv_obj_set_style_bg_color(limBar[i], col, LV_PART_INDICATOR);
    lv_obj_set_style_text_color(limPct[i], col, 0);
    lv_bar_set_value(limBar[i], (int32_t)(L.pct * 10), LV_ANIM_ON);
  }
  // Werte stammen aus der letzten Antwort von Claude Code im Terminal: Alter dazuschreiben
  int32_t age = cl.rlAge + since;
  if (ok && (cl.h5.have || cl.d7.have) && age >= 300) {
    lv_label_set_text(limAge, tr("Stand vor " + duration(age)).c_str());
    lv_obj_remove_flag(limAge, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(limAge, LV_OBJ_FLAG_HIDDEN);
  }
  if (ok && (cl.h5.have || cl.d7.have)) {
    lv_obj_add_flag(limInfo, LV_OBJ_FLAG_HIDDEN);
    if (!cl.d7.have) lv_obj_set_pos(limBox[0], 10, 24);
  } else {
    lv_obj_remove_flag(limInfo, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(limInfo, tr(cl.rlState == "nosub"
        ? "Abo-Limits: Claude Code meldet keine (API-Schlüssel statt Abo?)."
        : "Abo-Limits kommen nur von Claude Code im Terminal (claude). Die Claude-App liefert sie nicht.").c_str());
  }
}

static void addSession(const ClSession &s, int32_t extra) {
  const char *stText;
  lv_color_t stCol;
  stateStyle(s.state, stText, stCol);
  const int H = 42 + 18 * (int)s.agents.size();

  lv_obj_t *c = lv_obj_create(list);
  lv_obj_set_size(c, lv_pct(100), H);
  lv_obj_set_style_bg_color(c, COL_PANEL, 0);
  lv_obj_set_style_radius(c, 8, 0);
  lv_obj_set_style_border_width(c, s.state == "wait" ? 2 : 0, 0);
  lv_obj_set_style_border_color(c, COL_WARN, 0);
  lv_obj_set_style_pad_all(c, 0, 0);
  lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);

  // Zeile 1: Status, Titel, Alter
  lv_obj_t *dot = lv_obj_create(c);
  lv_obj_set_size(dot, 8, 8);
  lv_obj_set_pos(dot, 8, 8);
  lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(dot, stCol, 0);
  lv_obj_set_style_border_width(dot, 0, 0);
  lv_obj_t *st = label(c, F14, stCol, stText);
  lv_obj_set_pos(st, 22, 3);

  lv_obj_t *nm = label(c, F14, COL_TEXT, s.name);
  lv_label_set_long_mode(nm, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(nm, 290);
  lv_obj_set_pos(nm, 90, 3);

  int32_t age = s.age >= 0 ? s.age + extra : -1;
  lv_obj_t *ag = label(c, F14, COL_DIM, ago(age));
  lv_obj_align(ag, LV_ALIGN_TOP_RIGHT, -8, 3);

  // Zeile 2: was gerade passiert (Hooks) bzw. Projekt, Tokens
  String d = s.detail.length() ? s.detail : (s.project.length() ? s.project : String(""));
  if (s.state == "?") d = s.project + "  ·  Status: Hooks nicht eingerichtet";
  lv_obj_t *dl = label(c, F14, s.state == "wait" ? COL_WARN : COL_DIM, d);
  lv_label_set_long_mode(dl, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_width(dl, 350);
  lv_obj_set_pos(dl, 22, 21);
  if (s.tokens) {
    lv_obj_t *tk = label(c, F14, COL_DIM, tokens(s.tokens));
    lv_obj_align(tk, LV_ALIGN_TOP_RIGHT, -8, 21);
  }

  // Agents
  int y = 40;
  for (auto &a : s.agents) {
    lv_obj_t *al = label(c, F14, a.running ? COL_CLAUDE : COL_DIM,
                         String(ICON_ROBOT "  ") + a.desc + (a.running ? "" : "  – fertig"));
    lv_label_set_long_mode(al, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(al, 340);
    lv_obj_set_pos(al, 22, y);
    if (a.tokens) {
      lv_obj_t *at = label(c, F14, COL_DIM, tokens(a.tokens));
      lv_obj_align(at, LV_ALIGN_TOP_RIGHT, -8, y);
    }
    y += 18;
  }
}

static void addInfo(const String &text) {
  lv_obj_t *l = label(list, F14, COL_DIM, text);
  lv_obj_set_width(l, lv_pct(100));
  lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_pad_ver(l, 8, 0);
}

void clui_update() {
  uint32_t now = millis();
  static uint32_t lastLimitTick = 0;
  if (now - lastLimitTick > 20000) {   // Reset-Countdown weiterzaehlen
    lastLimitTick = now;
    if (cl.valid) updateLimits();
  }
  bool ageTick = now - lastAgeRefresh > 15000;   // "vor x min" auch ohne neue Daten weiterzaehlen
  if (cl.ver == shownVer && !ageTick) return;
  bool fresh = cl.ver != shownVer;
  shownVer = cl.ver;
  if (!cl.valid) return;

  if (fresh) {
    setCounter(cl.tok);
    lv_label_set_text(cntSub, tr("Letzte 5 h " + tokens(cl.tok5) + "  ·  " + String(cl.req) + " Anfragen").c_str());
    updateLimits();
  }

  // Sessions nur neu aufbauen, wenn sich dort etwas geaendert hat (Zaehler laeuft jede Sekunde)
  if (cl.sessSig == shownSessSig && !ageTick) return;
  shownSessSig = cl.sessSig;
  lastAgeRefresh = now;
  int32_t keep = lv_obj_get_scroll_y(page);
  lv_obj_clean(list);
  int32_t extra = (int32_t)((now - cl.at) / 1000);
  for (auto &s : cl.sessions) addSession(s, extra);
  if (cl.sessions.empty()) addInfo("Keine Claude-Code-Sessions in den letzten 3 Stunden.");
  if (!cl.hooks) {
    addInfo("Live-Status (läuft, wartet, fertig) und Agents: Hooks einrichten mit "
            "tools/pclink/claude_setup.py");
  }
  lv_obj_update_layout(page);
  lv_obj_scroll_to_y(page, keep, LV_ANIM_OFF);
}

// Gesamt-Tokens fuer die Kopfzeile: "4.506.958.258", zaehlt wie "Tokens heute" zur neuen echten Zahl hoch
static uint64_t totShown = 0, totFrom = 0, totTo = 0;
static int totAnimVar;
static uint64_t totDelta = 0;

String clui_grouped(uint64_t n) { return grouped(n); }

uint64_t clui_total_delta_take() {
  uint64_t d = totDelta;
  totDelta = 0;
  return d;
}

String clui_total_text() {
  if (!cl.valid || !pclink_connected() || !cl.all) return "";
  if (cl.all != totTo) {
    if (!totTo || cl.all < totShown) {   // erster Wert: ohne Animation
      totShown = totTo = cl.all;
    } else {
      totDelta += cl.all - totTo;
      totFrom = totShown;
      totTo = cl.all;
      lv_anim_t a;
      lv_anim_init(&a);
      lv_anim_set_var(&a, &totAnimVar);
      lv_anim_set_values(&a, 0, 1024);
      lv_anim_set_duration(&a, 700);
      lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
      lv_anim_set_custom_exec_cb(&a, [](lv_anim_t *, int32_t v) {
        totShown = totFrom + (uint64_t)((double)(totTo - totFrom) * v / 1024.0);
      });
      lv_anim_start(&a);
    }
  }
  return grouped(totShown);
}

bool clui_waiting() {
  if (!pclink_connected()) return false;
  for (auto &s : cl.sessions) if (s.state == "wait") return true;
  return false;
}

// ---------- Daten fuer frei gestaltete Seiten (lay_data) ----------
#include "lay/lay_data.h"
void clui_feed_layout() {
  static uint32_t fedVer = UINT32_MAX;
  static bool fedValid = false;
  bool valid = cl.valid && pclink_connected();
  if (!valid) {
    if (fedValid) lay_unset_prefix("claude.");
    fedValid = false;
    return;
  }
  // Limits: Reset als absolute Zeit, damit der Countdown ohne neue Daten weiterlaeuft
  time_t now = time(nullptr);
  if (cl.ver == fedVer && fedValid) return;
  fedVer = cl.ver;
  fedValid = true;
  lay_set_num("claude.today", cl.tok);
  lay_set_num("claude.total", (double)cl.all);
  ClLimit *lims[2] = {&cl.h5, &cl.d7};
  const char *keys[2] = {"claude.h5", "claude.d7"};
  for (int i = 0; i < 2; i++) {
    if (!lims[i]->have) { lay_unset(keys[i]); continue; }
    int32_t since = (millis() - cl.rlAt) / 1000;
    double resetAt = lims[i]->resetS >= 0 && now > 1700000000 ? (double)(now + lims[i]->resetS - since) : 0;
    lay_set_pct(keys[i], lims[i]->pct, "", resetAt);
  }
  int active = 0;
  const ClSession *top = nullptr;
  for (auto &s : cl.sessions) {
    if (s.state == "run" || s.state == "wait") active++;
    if (!top) top = &s;   // Liste kommt nach Wichtigkeit sortiert (wartet, arbeitet, ...)
  }
  lay_set_num("claude.sessions", active);
  if (top) {
    int code = top->state == "wait" ? 2 : top->state == "run" ? 1 : top->state == "err" ? 3 : 0;
    lay_set_num("claude.state.code", code);   // vor dem Text: das Widget liest ihn beim Text-Wechsel
    lay_set_text("claude.state", top->detail.c_str(), top->project.c_str());
  } else {
    lay_set_text("claude.state", "Keine Sitzung", "");
    lay_set_num("claude.state.code", 0);
  }
}
