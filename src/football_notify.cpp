#include "football_notify.h"
#include <Arduino.h>
#include <vector>
#include "football.h"
#include "football_ui.h"
#include "notify_ui.h"
#include "settings.h"
#include "ui.h"
#include "icons.h"
#include "theme.h"

struct Known {
  String id;
  char state;
  String detail;
  int16_t h, a;
  std::vector<String> seen;    // gemeldete Ereignisse (Art + Sekunde + Spieler)
  uint32_t goalAt = 0;         // letzte Tor-Meldung (millis), fuer das Nachtragen des Torschuetzen
  int8_t goalSide = 0;
};
static std::vector<Known> known;
static uint32_t lastVer = UINT32_MAX;

static void openMatch(const String &id) {
  ui_show_mode(MODE_FOOTBALL);
  fbui_open_match(id);
}

static void push(const Match &m, const String &type, const String &title, const String &text, const String &sub,
                 lv_color_t col, uint32_t dur = 9000) {
  Notify n;
  n.key = "fb-" + m.id + "-" + type;
  n.title = title;
  n.text = text;
  n.sub = sub;
  n.color = col;
  n.icon = ICON_FOOTBALL;
  n.durMs = dur;
  n.onTap = openMatch;
  n.arg = m.id;
  notify_push(n);
}

static String evKey(const MatchEvent &e) { return String(e.kind) + e.sec + e.who; }
static String score(const Match &m) { return String(m.homeScore < 0 ? 0 : m.homeScore) + ":" + String(m.awayScore < 0 ? 0 : m.awayScore); }
static String line(const Match &m) { return m.home + " " + score(m) + " " + m.away; }

// neuestes noch nicht gemeldetes Tor-Ereignis dieser Seite
static const MatchEvent *newestGoal(const Match &m, Known &k, int8_t side) {
  const MatchEvent *best = nullptr;
  for (auto &e : m.live) {
    if ((e.kind != 'g' && e.kind != 'p' && e.kind != 'o') || e.side != side) continue;
    bool seen = false;
    for (auto &s : k.seen) if (s == evKey(e)) seen = true;
    if (!seen && (!best || e.sec >= best->sec)) best = &e;
  }
  return best;
}

static String goalText(const MatchEvent *e) {
  if (!e) return "";
  String t = e->who;
  if (e->kind == 'p') t += " (Elfmeter)";
  if (e->kind == 'o') t += " (Eigentor)";
  return t;
}

static void process(const std::vector<Match> &all, bool (*watched)(const Match &)) {
  uint32_t now = millis();
  std::vector<String> still;
  for (auto &m : all) {
    if (!watched(m)) continue;
    still.push_back(m.id);
    Known *k = nullptr;
    for (auto &x : known) if (x.id == m.id) k = &x;
    if (!k) {   // zum ersten Mal gesehen (z.B. nach Neustart): nur merken, nichts melden
      Known n{m.id, m.state, m.detail, m.homeScore, m.awayScore};
      for (auto &e : m.live) n.seen.push_back(evKey(e));
      known.push_back(n);
      continue;
    }

    if (k->state == MS_PRE && m.state == MS_LIVE) {
      push(m, "start", "Anpfiff", m.home + " – " + m.away, LEAGUES[m.league].tag, COL_FB);
    }

    // Tore ueber den Spielstand (kommt sofort), Torschuetze aus den Ereignissen
    if (k->h >= 0 && k->a >= 0 && m.homeScore >= 0 && m.awayScore >= 0) {
      for (int8_t side = 1; side <= 2; side++) {
        int16_t before = side == 1 ? k->h : k->a, after = side == 1 ? m.homeScore : m.awayScore;
        if (after > before) {
          const MatchEvent *g = newestGoal(m, *k, side);
          String sub = g ? g->minute : m.detail;
          push(m, "goal", "TOR!  " + line(m), g ? goalText(g) : "für " + (side == 1 ? m.home : m.away), sub, COL_FB, 12000);
          if (g) k->seen.push_back(evKey(*g));
          k->goalAt = now;
          k->goalSide = side;
        } else if (after < before) {
          push(m, "goal", "Tor aberkannt", line(m), m.detail, COL_WARN);
        }
      }
    } else if (k->state != MS_LIVE && m.state == MS_LIVE && (m.homeScore > 0 || m.awayScore > 0)) {
      // erster Stand eines laufenden Spiels: nichts nachmelden
    }

    // Ereignisse: Karten melden, Torschuetzen nachtragen
    for (auto &e : m.live) {
      String key = evKey(e);
      bool seen = false;
      for (auto &s : k->seen) if (s == key) seen = true;
      if (seen) continue;
      k->seen.push_back(key);
      String team = e.side == 1 ? m.home : e.side == 2 ? m.away : String("");
      if (e.kind == 'y') {
        push(m, "card", "Gelbe Karte", e.who + (team.length() ? " (" + team + ")" : ""), e.minute, lv_color_hex(0xF5C518));
      } else if (e.kind == 'r') {
        push(m, "card", "Rote Karte", e.who + (team.length() ? " (" + team + ")" : ""), e.minute, COL_ERR, 12000);
      } else if ((e.kind == 'g' || e.kind == 'p' || e.kind == 'o') && e.side == k->goalSide && now - k->goalAt < 5UL * 60 * 1000) {
        Notify n;   // Torschuetze kam nach dem Spielstand: in die noch sichtbare Meldung eintragen, nicht neu aufpoppen
        n.key = "fb-" + m.id + "-goal";
        n.title = "TOR!  " + line(m);
        n.text = goalText(&e) + "  " + e.minute;
        notify_update(n);
      }
    }

    if (m.detail == "HT" && k->detail != "HT") push(m, "ht", "Halbzeit", line(m), LEAGUES[m.league].tag, COL_DIM);
    if (k->state == MS_LIVE && m.state == MS_POST) push(m, "end", "Spielende", line(m), status_text_de(m), COL_DIM, 12000);

    k->state = m.state;
    k->detail = m.detail;
    k->h = m.homeScore;
    k->a = m.awayScore;
    if (k->seen.size() > 40) k->seen.erase(k->seen.begin(), k->seen.begin() + 10);
  }
  // nicht mehr beobachtete Spiele vergessen
  for (size_t i = 0; i < known.size();) {
    bool keep = false;
    for (auto &id : still) if (id == known[i].id) keep = true;
    if (keep) i++;
    else known.erase(known.begin() + i);
  }
}

static bool isPinned(const Match &m) { return football_is_pinned(m.id); }

// ---------- Demo (ohne WLAN): simuliertes Spiel ----------
static int demoStep = -1;
static uint32_t demoAt = 0;
static bool isDemo(const Match &m) { return m.id == "demo"; }

static void demoTick() {
  if (demoStep < 0 || millis() - demoAt < 3000) return;
  demoAt = millis();
  Match m;
  m.id = "demo";
  m.league = 1;
  m.fetchDay = 0;
  m.kickoff = time(nullptr);
  m.home = "Bayern";
  m.away = "Dortmund";
  m.homeId = 132;
  m.awayId = 124;
  m.state = MS_PRE;
  m.detail = "";
  m.homeScore = m.awayScore = -1;
  auto ev = [](char k, int8_t side, uint32_t sec, const char *min, const char *who) {
    MatchEvent e{min, k, side, who, "", sec};
    return e;
  };
  switch (demoStep) {
    case 0: break;                                                      // vor dem Spiel (nur merken)
    case 1: m.state = MS_LIVE; m.detail = "1'"; m.homeScore = m.awayScore = 0; break;   // Anpfiff
    case 2: m.state = MS_LIVE; m.detail = "23'"; m.homeScore = 1; m.awayScore = 0; break;   // Tor, Schuetze fehlt noch
    case 3: m.state = MS_LIVE; m.detail = "24'"; m.homeScore = 1; m.awayScore = 0;          // Schuetze kommt nach + Gelb
      m.live = {ev('g', 1, 1350, "23'", "Musiala"), ev('y', 2, 1420, "24'", "Can")}; break;
    case 4: m.state = MS_LIVE; m.detail = "HT"; m.homeScore = 1; m.awayScore = 0;
      m.live = {ev('g', 1, 1350, "23'", "Musiala"), ev('y', 2, 1420, "24'", "Can")}; break;
    case 5: m.state = MS_LIVE; m.detail = "67'"; m.homeScore = 1; m.awayScore = 1;        // Tor mit Schuetze sofort
      m.live = {ev('g', 1, 1350, "23'", "Musiala"), ev('y', 2, 1420, "24'", "Can"), ev('p', 2, 4000, "67'", "Guirassy")}; break;
    case 6: m.state = MS_LIVE; m.detail = "81'"; m.homeScore = 1; m.awayScore = 1;
      m.live = {ev('g', 1, 1350, "23'", "Musiala"), ev('y', 2, 1420, "24'", "Can"), ev('p', 2, 4000, "67'", "Guirassy"),
                ev('r', 1, 4860, "81'", "Upamecano")}; break;
    default: m.state = MS_POST; m.detail = "FT"; m.homeScore = 1; m.awayScore = 1; break;
  }
  std::vector<Match> v{m};
  process(v, isDemo);
  Serial.printf("fbdemo Schritt %d\n", demoStep);
  if (++demoStep > 7) {
    demoStep = -1;
    for (size_t i = 0; i < known.size(); i++) if (known[i].id == "demo") { known.erase(known.begin() + i); break; }
  }
}

void fbnotify_demo_start() {
  for (size_t i = 0; i < known.size(); i++) if (known[i].id == "demo") { known.erase(known.begin() + i); break; }
  demoStep = 0;
  demoAt = 0;
}

void fbnotify_loop() {
  demoTick();
  uint32_t v = football_version();
  if (v == lastVer) return;
  lastVer = v;
  std::vector<Match> all;
  String status;
  football_snapshot(all, status);
  process(all, isPinned);
}
