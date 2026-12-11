#include "football.h"
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <time.h>
#include <algorithm>
#include "net.h"
#include "httpjson.h"

const League LEAGUES[] = {
  {"eng.1", "PL", "Premier League"},
  {"ger.1", "BL", "Bundesliga"},
  {"ita.1", "SA", "Serie A"},
  {"fra.1", "L1", "Ligue 1"},
  {"por.1", "LP", "Liga Portugal"},
  {"uefa.champions", "CL", "Champions League"},
};
const uint8_t LEAGUE_COUNT = sizeof(LEAGUES) / sizeof(LEAGUES[0]);

static const char *ESPN = "http://site.api.espn.com/apis/site/v2/sports/soccer/";
static const uint32_t FULL_INTERVAL_MS = 30UL * 60 * 1000;   // alle Ligen, 8 Tage
static const uint32_t LIVE_INTERVAL_MS = 45UL * 1000;        // laufende Spiele
static const int DAY_OFFSETS[] = {0, 1, -1, 2, 3, 4, 5, 6};   // heute zuerst

// ---------- geteilte Daten (Hintergrund-Task schreibt, UI liest) ----------
static SemaphoreHandle_t mtx;
static std::vector<Match> matches;
static volatile uint32_t version = 0;
static String lastError;
static time_t lastSuccess = 0;
static volatile bool fullRefreshOk = false;   // Signal an loop(): Pins aufraeumen

// ---------- nur im loop()-Task ----------
static std::vector<String> pins;
struct Fav { uint32_t id; String name; };
static std::vector<Fav> favs;

static JsonDocument scoreboardFilter, teamsFilter, summaryFilter;

// Match-Ansicht (UI setzt die ID, der Hintergrund-Task laedt)
static String detailWanted;          // unter mtx
static MatchDetail curDetail;        // unter mtx
static const uint32_t DETAIL_LIVE_MS = 30UL * 1000, DETAIL_IDLE_MS = 5UL * 60 * 1000;

static char eventKind(const char *type) {   // ESPN keyEvents type.type
  String t = type;
  if (t == "own-goal" || t.indexOf("own-goal") >= 0) return 'o';
  if (t.startsWith("penalty") && t.indexOf("scored") >= 0) return 'p';
  if (t.startsWith("goal")) return 'g';
  if (t.indexOf("red") >= 0) return 'r';
  if (t.indexOf("yellow") >= 0) return 'y';
  if (t == "substitution") return 's';
  if (t == "halftime") return 'h';
  if (t == "end-regular-time" || t == "full-time" || t == "end-extra-time") return 'f';
  return 0;
}

// ---------- Hilfsfunktionen ----------
static uint32_t ymdFor(int dayOffset) {
  time_t t = time(nullptr) + (time_t)dayOffset * 86400;
  struct tm tm;
  localtime_r(&t, &tm);
  return (tm.tm_year + 1900) * 10000 + (tm.tm_mon + 1) * 100 + tm.tm_mday;
}

static void buildFilters() {
  JsonObject ev = scoreboardFilter["events"].add<JsonObject>();
  ev["id"] = true;
  ev["date"] = true;
  ev["status"]["type"]["state"] = true;
  ev["status"]["type"]["shortDetail"] = true;
  JsonObject comp = ev["competitions"].add<JsonObject>();
  JsonObject dt = comp["details"].add<JsonObject>();   // Tore und Karten (fuer Benachrichtigungen)
  dt["clock"]["value"] = true;
  dt["clock"]["displayValue"] = true;
  dt["team"]["id"] = true;
  dt["scoringPlay"] = true;
  dt["yellowCard"] = true;
  dt["redCard"] = true;
  dt["ownGoal"] = true;
  dt["penaltyKick"] = true;
  dt["athletesInvolved"].add<JsonObject>()["displayName"] = true;
  JsonObject c = comp["competitors"].add<JsonObject>();
  c["homeAway"] = true;
  c["score"] = true;
  c["team"]["id"] = true;
  c["team"]["shortDisplayName"] = true;

  JsonObject t = teamsFilter["sports"].add<JsonObject>()["leagues"].add<JsonObject>()["teams"].add<JsonObject>();
  t["team"]["id"] = true;
  t["team"]["displayName"] = true;

  JsonObject bt = summaryFilter["boxscore"]["teams"].add<JsonObject>();
  bt["homeAway"] = true;
  JsonObject st = bt["statistics"].add<JsonObject>();
  st["name"] = true;
  st["displayValue"] = true;
  JsonObject k = summaryFilter["keyEvents"].add<JsonObject>();
  k["type"]["type"] = true;
  k["clock"]["value"] = true;
  k["clock"]["displayValue"] = true;
  k["team"]["id"] = true;
  k["participants"].add<JsonObject>()["athlete"]["displayName"] = true;
}

static bool fetchLeagueDay(uint8_t lg, uint32_t ymd) {
  String url = String(ESPN) + LEAGUES[lg].code + "/scoreboard?dates=" + String(ymd);
  JsonDocument doc(psramAllocator());
  String err;
  bool ok = false;
  for (int attempt = 0; attempt < 3 && !ok; attempt++) {   // ESPN antwortet gelegentlich zu langsam
    if (attempt) vTaskDelay(pdMS_TO_TICKS(1500));
    doc.clear();
    ok = httpGetJson(url, doc, scoreboardFilter, err);
  }
  if (!ok) {
    xSemaphoreTake(mtx, portMAX_DELAY);
    lastError = String(LEAGUES[lg].tag) + ": " + err;
    xSemaphoreGive(mtx);
    Serial.printf("Fussball %s %u: %s\n", LEAGUES[lg].tag, ymd, err.c_str());
    return false;
  }

  std::vector<Match> fresh;
  for (JsonObject ev : doc["events"].as<JsonArray>()) {
    Match m;
    m.id = ev["id"].as<String>();
    m.league = lg;
    m.fetchDay = ymd;
    m.kickoff = isoToUtc(ev["date"] | "");
    const char *st = ev["status"]["type"]["state"] | "pre";
    m.state = strcmp(st, "in") == 0 ? MS_LIVE : strcmp(st, "post") == 0 ? MS_POST : MS_PRE;
    m.detail = ev["status"]["type"]["shortDetail"] | "";
    m.homeId = m.awayId = 0;
    m.homeScore = m.awayScore = -1;
    for (JsonObject c : ev["competitions"][0]["competitors"].as<JsonArray>()) {
      bool home = strcmp(c["homeAway"] | "", "home") == 0;
      String name = c["team"]["shortDisplayName"] | "?";
      uint32_t id = c["team"]["id"].as<String>().toInt();
      int16_t score = c["score"].isNull() ? -1 : (int16_t)c["score"].as<String>().toInt();
      if (home) { m.home = name; m.homeId = id; m.homeScore = score; }
      else { m.away = name; m.awayId = id; m.awayScore = score; }
    }
    if (m.state == MS_PRE) m.homeScore = m.awayScore = -1;
    if (m.state == MS_LIVE) {
      for (JsonObject d : ev["competitions"][0]["details"].as<JsonArray>()) {
        MatchEvent e;
        bool goal = d["scoringPlay"] | false;
        e.kind = goal ? ((d["ownGoal"] | false) ? 'o' : (d["penaltyKick"] | false) ? 'p' : 'g')
                      : (d["redCard"] | false) ? 'r' : (d["yellowCard"] | false) ? 'y' : 0;
        if (!e.kind) continue;
        e.minute = d["clock"]["displayValue"] | "";
        e.sec = (uint32_t)(d["clock"]["value"] | 0.0f);
        uint32_t tid = d["team"]["id"].as<String>().toInt();
        e.side = tid == m.homeId ? 1 : tid == m.awayId ? 2 : 0;
        e.who = d["athletesInvolved"][0]["displayName"] | "";
        m.live.push_back(e);
      }
    }
    fresh.push_back(m);
  }

  xSemaphoreTake(mtx, portMAX_DELAY);
  matches.erase(std::remove_if(matches.begin(), matches.end(), [&](const Match &x) {
    if (x.league == lg && x.fetchDay == ymd) return true;
    for (auto &f : fresh) if (f.id == x.id) return true;   // doppelte Spiele vermeiden
    return false;
  }), matches.end());
  matches.insert(matches.end(), fresh.begin(), fresh.end());
  lastSuccess = time(nullptr);
  version++;
  xSemaphoreGive(mtx);
  return true;
}

static bool fullRefresh() {
  bool allOk = true;
  for (int d : DAY_OFFSETS) {
    uint32_t ymd = ymdFor(d);
    for (uint8_t lg = 0; lg < LEAGUE_COUNT; lg++) {
      if (!fetchLeagueDay(lg, ymd)) allOk = false;
      vTaskDelay(pdMS_TO_TICKS(50));
    }
  }
  // Spiele ausserhalb des Fensters (aelter als gestern) entfernen
  uint32_t oldest = ymdFor(-1);
  xSemaphoreTake(mtx, portMAX_DELAY);
  matches.erase(std::remove_if(matches.begin(), matches.end(),
                               [&](const Match &x) { return x.fetchDay < oldest; }), matches.end());
  if (allOk) lastError = "";
  version++;
  xSemaphoreGive(mtx);
  Serial.printf("Fussball: Vollabgleich %s, %u Spiele\n", allOk ? "ok" : "mit Fehlern", (unsigned)matches.size());
  return allOk;
}

static void liveRefresh() {
  time_t now = time(nullptr);
  std::vector<std::pair<uint8_t, uint32_t>> todo;
  xSemaphoreTake(mtx, portMAX_DELAY);
  for (auto &m : matches) {
    bool active = m.state == MS_LIVE ||
                  (m.state == MS_PRE && m.kickoff <= now + 10 * 60 && m.kickoff >= now - 3 * 3600);
    if (!active) continue;
    auto key = std::make_pair(m.league, m.fetchDay);
    if (std::find(todo.begin(), todo.end(), key) == todo.end()) todo.push_back(key);
  }
  xSemaphoreGive(mtx);
  for (auto &k : todo) fetchLeagueDay(k.first, k.second);
}

// ---------- Match-Ansicht: ESPN summary (Statistik + Ereignisse) ----------
static const struct { const char *name; const char *label; bool pct; } STATS[] = {
  {"possessionPct", "Ballbesitz", true}, {"totalShots", "Schüsse", false}, {"shotsOnTarget", "Aufs Tor", false},
  {"wonCorners", "Ecken", false}, {"foulsCommitted", "Fouls", false}, {"offsides", "Abseits", false},
  {"saves", "Paraden", false}, {"yellowCards", "Gelbe Karten", false}, {"redCards", "Rote Karten", false},
};

static void fetchDetail(const String &id) {
  uint8_t lg = 255;
  uint32_t homeId = 0, awayId = 0;
  xSemaphoreTake(mtx, portMAX_DELAY);
  for (auto &m : matches) if (m.id == id) { lg = m.league; homeId = m.homeId; awayId = m.awayId; break; }
  xSemaphoreGive(mtx);
  if (lg == 255) return;

  String url = String(ESPN) + LEAGUES[lg].code + "/summary?event=" + id;
  JsonDocument doc(psramAllocator());
  String err;
  bool ok = httpGetJson(url, doc, summaryFilter, err, 20000);
  MatchDetail d;
  d.id = id;
  if (!ok) {
    d.error = err;
  } else {
    d.loaded = true;
    JsonArray teams = doc["boxscore"]["teams"].as<JsonArray>();
    for (auto &s : STATS) {
      MatchStat ms{s.label, "", "", 0, 0};
      bool found = false;
      for (JsonObject t : teams) {
        bool home = strcmp(t["homeAway"] | "", "home") == 0;
        for (JsonObject x : t["statistics"].as<JsonArray>()) {
          if (strcmp(x["name"] | "", s.name)) continue;
          String v = x["displayValue"] | "";
          float f = v.toFloat();
          if (s.pct) v = String((int)lroundf(f)) + " %";
          if (home) { ms.home = v; ms.h = f; } else { ms.away = v; ms.a = f; }
          found = true;
        }
      }
      if (found) d.stats.push_back(ms);
    }
    for (JsonObject k : doc["keyEvents"].as<JsonArray>()) {
      MatchEvent e;
      e.kind = eventKind(k["type"]["type"] | "");
      if (!e.kind) continue;
      e.minute = k["clock"]["displayValue"] | "";
      e.sec = (uint32_t)(k["clock"]["value"] | 0.0f);
      uint32_t tid = k["team"]["id"].as<String>().toInt();
      e.side = tid && tid == homeId ? 1 : tid && tid == awayId ? 2 : 0;
      e.who = k["participants"][0]["athlete"]["displayName"] | "";
      e.who2 = k["participants"][1]["athlete"]["displayName"] | "";
      d.events.insert(d.events.begin(), e);   // neueste zuerst
    }
  }
  xSemaphoreTake(mtx, portMAX_DELAY);
  if (detailWanted == id) {
    if (!ok && curDetail.id == id && curDetail.loaded) {
      curDetail.error = err;                      // alte Daten behalten, nur Fehler merken
    } else {
      d.version = curDetail.version + 1;
      curDetail = d;
    }
    curDetail.version++;
  }
  xSemaphoreGive(mtx);
  if (!ok) Serial.printf("Fussball Details %s: %s\n", id.c_str(), err.c_str());
}

static void footballTask(void *) {
  uint32_t lastFull = 0, lastLive = 0, lastDetail = 0;
  String detailDone;
  bool haveFull = false;
  for (;;) {
    if (WiFi.status() == WL_CONNECTED && time_valid()) {
      uint32_t now = millis();
      // Match-Ansicht offen: Details laden (live alle 30 s, sonst alle 5 min)
      xSemaphoreTake(mtx, portMAX_DELAY);
      String want = detailWanted;
      bool live = false;
      for (auto &m : matches) if (m.id == want) live = m.state == MS_LIVE;
      xSemaphoreGive(mtx);
      if (want.length() && (want != detailDone || now - lastDetail > (live ? DETAIL_LIVE_MS : DETAIL_IDLE_MS))) {
        fetchDetail(want);
        detailDone = want;
        lastDetail = millis();
        now = millis();
      }
      if (!haveFull || now - lastFull > FULL_INTERVAL_MS) {
        bool ok = fullRefresh();
        haveFull = true;
        lastFull = ok ? millis() : millis() - FULL_INTERVAL_MS + 5UL * 60 * 1000;   // bei Fehler in 5 min nochmal
        if (ok) fullRefreshOk = true;
        lastLive = millis();
      } else if (now - lastLive > LIVE_INTERVAL_MS) {
        lastLive = now;
        liveRefresh();
      }
    }
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

// ---------- Pins & Favoriten (NVS "fb") ----------
static void savePins() {
  String s;
  for (auto &p : pins) { if (s.length()) s += ','; s += p; }
  Preferences pr;
  pr.begin("fb", false);
  pr.putString("pins", s);
  pr.end();
}

static void saveFavs() {
  String s;
  for (auto &f : favs) { if (s.length()) s += ';'; s += String(f.id) + '|' + f.name; }
  Preferences pr;
  pr.begin("fb", false);
  pr.putString("favs", s);
  pr.end();
}

static void loadStore() {
  Preferences pr;
  pr.begin("fb", true);
  String p = pr.getString("pins", "");
  String f = pr.getString("favs", "");
  pr.end();
  int start = 0;
  while (start < (int)p.length()) {
    int e = p.indexOf(',', start);
    if (e < 0) e = p.length();
    if (e > start) pins.push_back(p.substring(start, e));
    start = e + 1;
  }
  start = 0;
  while (start < (int)f.length()) {
    int e = f.indexOf(';', start);
    if (e < 0) e = f.length();
    String item = f.substring(start, e);
    int bar = item.indexOf('|');
    if (bar > 0) favs.push_back({(uint32_t)item.substring(0, bar).toInt(), item.substring(bar + 1)});
    start = e + 1;
  }
}

bool football_is_pinned(const String &id) {
  return std::find(pins.begin(), pins.end(), id) != pins.end();
}

void football_toggle_pin(const String &id) {
  auto it = std::find(pins.begin(), pins.end(), id);
  if (it != pins.end()) pins.erase(it);
  else {
    pins.push_back(id);
    if (pins.size() > 40) pins.erase(pins.begin());
  }
  savePins();
  version++;
}

void football_detail_request(const String &id) {
  xSemaphoreTake(mtx, portMAX_DELAY);
  detailWanted = id;
  if (curDetail.id != id) {
    uint32_t v = curDetail.version + 1;
    curDetail = MatchDetail();
    curDetail.id = id;
    curDetail.version = v;
  }
  xSemaphoreGive(mtx);
}

void football_detail_snapshot(MatchDetail &out) {
  xSemaphoreTake(mtx, portMAX_DELAY);
  out = curDetail;
  xSemaphoreGive(mtx);
}

uint32_t football_detail_version() { return curDetail.version; }

bool football_is_favorite(uint32_t teamId) {
  for (auto &f : favs) if (f.id == teamId) return true;
  return false;
}

// ---------- oeffentlich ----------
void football_begin() {
  mtx = xSemaphoreCreateMutex();
  buildFilters();
  loadStore();
  Serial.printf("Fussball: %u Pins, %u Lieblingsteams\n", (unsigned)pins.size(), (unsigned)favs.size());
  xTaskCreatePinnedToCore(footballTask, "football", 12288, nullptr, 1, nullptr, 0);
}

void football_loop() {
  if (!fullRefreshOk) return;
  fullRefreshOk = false;
  // Pins von Spielen entfernen, die nicht mehr im Datenfenster sind
  xSemaphoreTake(mtx, portMAX_DELAY);
  size_t before = pins.size();
  pins.erase(std::remove_if(pins.begin(), pins.end(), [](const String &id) {
    for (auto &m : matches) if (m.id == id) return false;
    return true;
  }), pins.end());
  xSemaphoreGive(mtx);
  if (pins.size() != before) savePins();
}

uint32_t football_version() { return version; }

void football_snapshot(std::vector<Match> &out, String &status) {
  xSemaphoreTake(mtx, portMAX_DELAY);
  out = matches;
  if (lastSuccess == 0) {
    status = lastError.length() ? "Keine Daten: " + lastError : "Lade Spiele …";
  } else {
    struct tm tm;
    localtime_r(&lastSuccess, &tm);
    char buf[40];
    snprintf(buf, sizeof(buf), "Aktualisiert %02d:%02d", tm.tm_hour, tm.tm_min);
    status = buf;
    if (lastError.length()) status += "  (Fehler: " + lastError + ")";
  }
  xSemaphoreGive(mtx);
  std::sort(out.begin(), out.end(), [](const Match &a, const Match &b) {
    return a.kickoff != b.kickoff ? a.kickoff < b.kickoff : a.league < b.league;
  });
}

String status_text_de(const Match &m) {
  if (m.state == MS_PRE) {
    if (m.detail.indexOf("Postponed") >= 0) return "versch.";
    struct tm tm;
    localtime_r(&m.kickoff, &tm);
    char buf[8];
    snprintf(buf, sizeof(buf), "%02d:%02d", tm.tm_hour, tm.tm_min);
    return buf;
  }
  const String &d = m.detail;
  if (d == "HT") return "Pause";
  if (d == "FT") return "Ende";
  if (d == "AET") return "n.V.";
  if (d.indexOf("Pen") >= 0) return "n.E.";
  if (d.indexOf("Postponed") >= 0) return "versch.";
  if (d.indexOf("Cancel") >= 0) return "abges.";
  if (d.indexOf("Abandon") >= 0) return "abgebr.";
  return d;
}

// ---------- Einstellungsseite ----------
static String esc(const String &s) {
  String o;
  for (char c : s) {
    if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '&') o += "&amp;";
    else if (c == '"') o += "&quot;"; else if (c == '\'') o += "&#39;"; else o += c;
  }
  return o;
}

String football_web_section() {
  String h = F("<h2>Lieblingsteams</h2><div class='card'>");
  if (favs.empty()) h += F("<small>Noch keine Lieblingsteams. Ihre Spiele erscheinen automatisch unter &bdquo;Meine&ldquo;.</small>");
  for (auto &f : favs) {
    h += "<form method='POST' action='/fav/del' style='display:flex;align-items:center;gap:8px;margin:4px 0'>"
         "<input type='hidden' name='id' value='" + String(f.id) + "'><span style='flex:1'>" + esc(f.name) +
         "</span><button class='grey' style='margin:0;padding:6px 12px'>Entfernen</button></form>";
  }
  h += F("<label>Liga</label><select id='lg' onchange='loadTeams()'>");
  for (uint8_t i = 0; i < LEAGUE_COUNT; i++) {
    h += String("<option value='") + LEAGUES[i].code + "'>" + LEAGUES[i].name + "</option>";
  }
  h += F("</select><label>Team</label><select id='team'><option>Lade …</option></select>"
         "<button type='button' onclick='addFav()'>Hinzuf&uuml;gen</button></div>"
         "<script>"
         "async function loadTeams(){const s=document.getElementById('team');s.innerHTML='<option>Lade …</option>';"
         "try{const r=await fetch('/api/teams?lg='+document.getElementById('lg').value);const t=await r.json();"
         "s.innerHTML='';t.forEach(x=>s.add(new Option(x.name,x.id)));}catch(e){s.innerHTML='<option>Fehler beim Laden</option>';}}"
         "async function addFav(){const s=document.getElementById('team');if(!s.value||isNaN(s.value))return;"
         "const b=new URLSearchParams({id:s.value,name:s.options[s.selectedIndex].text});"
         "await fetch('/fav/add',{method:'POST',body:b});location.reload();}"
         "loadTeams();</script>");
  return h;
}

void football_web_routes(WebServer &server) {
  server.on("/api/teams", HTTP_GET, [&server] {
    String code = server.arg("lg");
    bool known = false;
    for (uint8_t i = 0; i < LEAGUE_COUNT; i++) if (code == LEAGUES[i].code) known = true;
    if (!known) { server.send(400, "text/plain", "unbekannte Liga"); return; }
    JsonDocument doc(psramAllocator());
    String err;
    if (!httpGetJson(String(ESPN) + code + "/teams", doc, teamsFilter, err)) {
      server.send(502, "text/plain", err);
      return;
    }
    std::vector<std::pair<String, String>> teams;
    for (JsonObject t : doc["sports"][0]["leagues"][0]["teams"].as<JsonArray>()) {
      teams.push_back({t["team"]["displayName"].as<String>(), t["team"]["id"].as<String>()});
    }
    std::sort(teams.begin(), teams.end());
    JsonDocument out;
    JsonArray arr = out.to<JsonArray>();
    for (auto &t : teams) {
      JsonObject o = arr.add<JsonObject>();
      o["id"] = t.second;
      o["name"] = t.first;
    }
    String body;
    serializeJson(out, body);
    server.send(200, "application/json; charset=utf-8", body);
  });

  server.on("/fav/add", HTTP_POST, [&server] {
    uint32_t id = server.arg("id").toInt();
    String name = server.arg("name");
    name.replace("|", " ");
    name.replace(";", " ");
    if (id && !football_is_favorite(id) && favs.size() < 20) {
      favs.push_back({id, name.substring(0, 40)});
      saveFavs();
      version++;
    }
    server.send(200, "text/plain", "ok");
  });

  server.on("/fav/del", HTTP_POST, [&server] {
    uint32_t id = server.arg("id").toInt();
    favs.erase(std::remove_if(favs.begin(), favs.end(), [&](const Fav &f) { return f.id == id; }), favs.end());
    saveFavs();
    version++;
    server.sendHeader("Location", "/?saved=1");
    server.send(303);
  });
}
