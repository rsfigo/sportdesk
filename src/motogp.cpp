#include "motogp.h"
#include <WiFi.h>
#include <ArduinoJson.h>
#include <algorithm>
#include "net.h"
#include "httpjson.h"

static const char *API = "https://api.motogp.pulselive.com/motogp/";
static const uint32_t CAL_INTERVAL_MS = 3UL * 3600 * 1000;      // Kalender + Zeitplan
static const uint32_t RES_INTERVAL_MS = 3UL * 3600 * 1000;      // Ergebnisse ausserhalb eines GP-Wochenendes
static const uint32_t RES_WEEKEND_MS = 10UL * 60 * 1000;        // ... waehrend eines GP-Wochenendes
static const uint32_t RETRY_MS = 5UL * 60 * 1000;

// ---------- geteilte Daten (Task schreibt, UI liest) ----------
static SemaphoreHandle_t mtx;
static GpData data;
static volatile uint32_t version = 0;
static time_t lastSuccess = 0;
static String lastError;

// ---------- nur im Task ----------
struct Season { String id; int year = 0; };
static Season curSeason, prevSeason;
static String catId;   // MotoGP-Klasse in der Ergebnis-API

// ---------- Namen ----------
static const struct { const char *code, *de; } GP_NAMES[] = {
  {"THA", "Thailand"}, {"QAT", "Katar"}, {"BRA", "Brasilien"}, {"ARG", "Argentinien"}, {"AME", "Amerika"},
  {"USA", "USA"}, {"SPA", "Spanien"}, {"FRA", "Frankreich"}, {"ITA", "Italien"}, {"CAT", "Katalonien"},
  {"NED", "Niederlande"}, {"GER", "Deutschland"}, {"CZE", "Tschechien"}, {"GBR", "Großbritannien"},
  {"AUT", "Österreich"}, {"RSM", "San Marino"}, {"ARA", "Aragón"}, {"POR", "Portugal"}, {"JPN", "Japan"},
  {"MAL", "Malaysia"}, {"INA", "Indonesien"}, {"AUS", "Australien"}, {"VAL", "Valencia"}, {"HUN", "Ungarn"},
  {"KAZ", "Kasachstan"}, {"IND", "Indien"}, {"EMI", "Emilia-Romagna"}, {"CHN", "China"}, {"TUR", "Türkei"},
};

static String titleCase(String n) {
  n.trim();
  n.toLowerCase();
  bool up = true;
  for (unsigned k = 0; k < n.length(); k++) {
    if (up && n[k] >= 'a' && n[k] <= 'z') n.setCharAt(k, n[k] - 32);
    up = n[k] == ' ' || n[k] == '-';
  }
  return n;
}

static String gpTitle(const String &code, const char *name) {
  for (auto &g : GP_NAMES) if (code == g.code) return String("GP ") + g.de;
  // Fallback: "XYZ GRAND PRIX OF THE SOMETHING" -> "GP Something"
  String n = name ? name : "";
  n.trim();
  int i = n.indexOf("GRAND PRIX OF ");
  if (i >= 0) n = n.substring(i + 14);
  if (n.startsWith("THE ")) n = n.substring(4);
  return "GP " + titleCase(n);
}

String gp_session_name_de(const String &c) {
  if (c == "FP1") return "Training 1";
  if (c == "FP2") return "Training 2";
  if (c == "PR") return "Practice";
  if (c == "Q1") return "Quali 1";
  if (c == "Q2") return "Quali 2";
  if (c == "SPR") return "Sprint";
  if (c == "WUP") return "Warm-up";
  if (c == "RAC") return "Rennen";
  return c;
}

// ---------- Abruf ----------
static void setError(const String &e) {
  xSemaphoreTake(mtx, portMAX_DELAY);
  lastError = e;
  xSemaphoreGive(mtx);
}

static void markSuccess() {
  xSemaphoreTake(mtx, portMAX_DELAY);
  lastSuccess = time(nullptr);
  version++;
  xSemaphoreGive(mtx);
}

static bool getJson(const String &path, JsonDocument &doc, JsonDocument &filter) {
  String err;
  for (int attempt = 0; attempt < 3; attempt++) {
    if (attempt) vTaskDelay(pdMS_TO_TICKS(2000));
    doc.clear();
    uint32_t t0 = millis();
    if (httpGetJson(String(API) + path, doc, filter, err, 20000)) {
      Serial.printf("MotoGP %s ok (%lu ms)\n", path.substring(0, 40).c_str(), (unsigned long)(millis() - t0));
      return true;
    }
    if (err == "HTTP 404" || err == "HTTP 410") break;   // gibt es (noch) nicht
  }
  Serial.printf("MotoGP %s: %s\n", path.c_str(), err.c_str());
  if (err != "HTTP 404") setError(err);   // 404 = Saison ohne Daten, kein echter Fehler
  return false;
}

static bool loadSeasons() {
  JsonDocument filter, doc(psramAllocator());
  JsonObject f = filter.add<JsonObject>();
  f["id"] = true;
  f["year"] = true;
  f["current"] = true;
  if (!getJson("v1/results/seasons", doc, filter)) return false;
  for (JsonObject s : doc.as<JsonArray>()) {
    if (s["current"] | false) {
      curSeason.id = s["id"].as<String>();
      curSeason.year = s["year"] | 0;
    }
  }
  if (!curSeason.year) return false;
  for (JsonObject s : doc.as<JsonArray>()) {
    if ((s["year"] | 0) == curSeason.year - 1) {
      prevSeason.id = s["id"].as<String>();
      prevSeason.year = curSeason.year - 1;
    }
  }
  return true;
}

static bool loadCategory() {
  JsonDocument filter, doc(psramAllocator());
  JsonObject f = filter.add<JsonObject>();
  f["id"] = true;
  f["name"] = true;
  if (!getJson("v1/results/categories?seasonUuid=" + curSeason.id, doc, filter)) return false;
  for (JsonObject c : doc.as<JsonArray>()) {
    if (String(c["name"] | "").startsWith("MotoGP")) catId = c["id"].as<String>();
  }
  return catId.length() > 0;
}

static bool fetchCalendar(int year, std::vector<GpEvent> &out) {
  JsonDocument filter, doc(psramAllocator());
  JsonObject f = filter.add<JsonObject>();
  f["kind"] = true;
  f["shortname"] = true;
  f["name"] = true;
  f["date_start"] = true;
  f["date_end"] = true;
  f["status"] = true;
  f["circuit"]["name"] = true;
  JsonObject b = f["broadcasts"].add<JsonObject>();
  b["shortname"] = true;
  b["date_start"] = true;
  b["date_end"] = true;
  b["type"] = true;
  b["category"]["acronym"] = true;
  if (!getJson("v1/events?seasonYear=" + String(year), doc, filter)) return false;

  std::vector<GpEvent> evs;
  for (JsonObject e : doc.as<JsonArray>()) {
    if (strcmp(e["kind"] | "", "GP") != 0) continue;
    GpEvent g;
    g.shortName = e["shortname"] | "";
    g.title = gpTitle(g.shortName, e["name"] | "");
    g.circuit = e["circuit"]["name"] | "";
    g.start = isoToUtc(e["date_start"] | "");
    g.end = isoToUtc(e["date_end"] | "");
    g.finished = strcmp(e["status"] | "", "FINISHED") == 0;
    g.season = year;
    for (JsonObject s : e["broadcasts"].as<JsonArray>()) {
      if (strcmp(s["type"] | "", "SESSION") != 0) continue;
      if (strcmp(s["category"]["acronym"] | "", "MGP") != 0) continue;
      GpSession ss;
      ss.code = s["shortname"] | "";
      ss.start = isoToUtc(s["date_start"] | "");
      ss.end = isoToUtc(s["date_end"] | "");
      g.sessions.push_back(ss);
    }
    std::sort(g.sessions.begin(), g.sessions.end(), [](const GpSession &a, const GpSession &b) { return a.start < b.start; });
    evs.push_back(g);
  }
  std::sort(evs.begin(), evs.end(), [](const GpEvent &a, const GpEvent &b) { return a.start < b.start; });
  for (size_t i = 0; i < evs.size(); i++) evs[i].round = i + 1;
  out.insert(out.end(), evs.begin(), evs.end());
  return true;
}

static bool loadCalendar() {
  std::vector<GpEvent> cal;
  if (!fetchCalendar(curSeason.year, cal)) return false;
  time_t now = time(nullptr);
  bool upcoming = false;
  for (auto &e : cal) if (!e.finished && e.end > now) upcoming = true;
  if (!upcoming) fetchCalendar(curSeason.year + 1, cal);   // Saison vorbei, naechste schon da?
  xSemaphoreTake(mtx, portMAX_DELAY);
  data.calendar = cal;
  version++;
  xSemaphoreGive(mtx);
  Serial.printf("MotoGP: Kalender %u GPs\n", (unsigned)cal.size());
  return true;
}

// letzter beendeter GP einer Saison (Tests ausgenommen)
static bool lastFinishedGp(const Season &s, String &id, String &title) {
  JsonDocument filter, doc(psramAllocator());
  JsonObject f = filter.add<JsonObject>();
  f["id"] = true;
  f["short_name"] = true;
  f["name"] = true;
  f["test"] = true;
  f["date_end"] = true;
  if (!getJson("v1/results/events?seasonUuid=" + s.id + "&isFinished=true", doc, filter)) return false;
  String best;
  for (JsonObject e : doc.as<JsonArray>()) {
    if (e["test"] | false) continue;
    String end = e["date_end"] | "";
    if (end > best) {
      best = end;
      id = e["id"].as<String>();
      title = gpTitle(e["short_name"] | "", e["name"] | "") + " " + String(s.year);
    }
  }
  return best.length() > 0;
}

static String lapTime(const char *t) {
  String s = t ? t : "";
  if (s.startsWith("0") && s.length() > 5) s = s.substring(1);   // "01:27.844" -> "1:27.844"
  return s;
}

static bool fetchClassification(const String &sessionId, bool quali, std::vector<GpRow> &rows) {
  JsonDocument filter, doc(psramAllocator());
  JsonObject c = filter["classification"].add<JsonObject>();
  c["position"] = true;
  c["rider"]["full_name"] = true;
  c["rider"]["number"] = true;
  c["constructor"]["name"] = true;
  c["gap"]["first"] = true;
  c["gap"]["lap"] = true;
  c["time"] = true;
  c["best_lap"]["time"] = true;
  c["points"] = true;
  if (!getJson("v1/results/session/" + sessionId + "/classification?test=false", doc, filter)) return false;
  for (JsonObject r : doc["classification"].as<JsonArray>()) {
    GpRow row;
    row.pos = r["position"].isNull() ? -1 : (int16_t)(r["position"] | 0);
    row.number = r["rider"]["number"] | 0;
    row.rider = r["rider"]["full_name"] | "?";
    row.team = r["constructor"]["name"] | "";
    row.points = -1;
    if (quali) {
      row.value = r["best_lap"]["time"].isNull() ? String("–") : lapTime(r["best_lap"]["time"]);
    } else {
      int pts = r["points"] | 0;
      if (pts > 0) row.points = pts;
      String lap = r["gap"]["lap"] | "0";
      if (row.pos < 0) row.value = "Ausfall";
      else if (row.pos == 1) row.value = lapTime(r["time"] | "");
      else if (lap != "0" && lap.length()) row.value = "+" + lap + (lap == "1" ? " Runde" : " Runden");
      else row.value = String("+") + (r["gap"]["first"] | "");
    }
    rows.push_back(row);
  }
  return true;
}

static bool loadResults(const Season &s) {
  String evId, title;
  if (!lastFinishedGp(s, evId, title)) return false;

  JsonDocument filter, doc(psramAllocator());
  JsonObject f = filter.add<JsonObject>();
  f["id"] = true;
  f["type"] = true;
  f["number"] = true;
  if (!getJson("v1/results/sessions?eventUuid=" + evId + "&categoryUuid=" + catId, doc, filter)) return false;
  String rac, spr, q1, q2;
  for (JsonObject x : doc.as<JsonArray>()) {
    String type = x["type"] | "";
    int num = x["number"] | 0;
    if (type == "RAC") rac = x["id"].as<String>();
    else if (type == "SPR") spr = x["id"].as<String>();
    else if (type == "Q" && num == 1) q1 = x["id"].as<String>();
    else if (type == "Q" && num == 2) q2 = x["id"].as<String>();
  }

  std::vector<GpRow> race, sprint, quali, tmp;
  if (rac.length()) fetchClassification(rac, false, race);
  if (spr.length()) fetchClassification(spr, false, sprint);
  // Startaufstellung: Q2 = Plaetze 1-12, Q1 ab Platz 3 = Plaetze 13+
  if (q2.length()) fetchClassification(q2, true, quali);
  if (q1.length() && fetchClassification(q1, true, tmp)) {
    for (auto &r : tmp) {
      if (quali.empty()) { quali.push_back(r); continue; }   // kein Q2: Q1 komplett
      if (r.pos >= 3) { r.pos += 10; quali.push_back(r); }
      else if (r.pos < 0) quali.push_back(r);
    }
  }

  xSemaphoreTake(mtx, portMAX_DELAY);
  data.resultTitle = title;
  data.tables[GT_RACE] = race;
  data.tables[GT_SPRINT] = sprint;
  data.tables[GT_QUALI] = quali;
  version++;
  xSemaphoreGive(mtx);
  Serial.printf("MotoGP: Ergebnisse %s (Rennen %u, Sprint %u, Quali %u)\n", title.c_str(),
                (unsigned)race.size(), (unsigned)sprint.size(), (unsigned)quali.size());
  return true;
}

static bool loadStandings(const Season &s) {
  JsonDocument filter, doc(psramAllocator());
  JsonObject r = filter["classification"]["rider"].add<JsonObject>();
  r["position"] = true;
  r["rider"]["full_name"] = true;
  r["rider"]["number"] = true;
  r["constructor"]["name"] = true;
  r["points"] = true;
  r["pointsFromFirst"] = true;
  if (!getJson("v2/results/world-standings?type=rider&season=" + s.id + "&category=" + catId, doc, filter)) return false;
  std::vector<GpRow> rows;
  for (JsonObject x : doc["classification"]["rider"].as<JsonArray>()) {
    GpRow row;
    row.pos = x["position"] | 0;
    row.number = x["rider"]["number"] | 0;
    row.rider = x["rider"]["full_name"] | "?";
    row.team = x["constructor"]["name"] | "";
    row.points = x["points"] | 0;
    int behind = x["pointsFromFirst"] | 0;
    row.value = behind > 0 ? "-" + String(behind) : String("");
    rows.push_back(row);
  }
  if (rows.empty()) return false;
  xSemaphoreTake(mtx, portMAX_DELAY);
  data.tables[GT_STAND] = rows;
  data.standYear = s.year;
  version++;
  xSemaphoreGive(mtx);
  Serial.printf("MotoGP: WM-Stand %d, %u Fahrer\n", s.year, (unsigned)rows.size());
  return true;
}

// Ergebnisse + WM-Stand: aktuelle Saison, sonst (vor dem ersten GP) die vorherige
static bool loadResultsAndStandings() {
  bool ok = loadResults(curSeason) || (prevSeason.id.length() && loadResults(prevSeason));
  bool ok2 = loadStandings(curSeason) || (prevSeason.id.length() && loadStandings(prevSeason));
  return ok && ok2;
}

static bool weekendActive() {
  time_t now = time(nullptr);
  xSemaphoreTake(mtx, portMAX_DELAY);
  bool active = false;
  for (auto &e : data.calendar)
    if (now >= e.start - 6 * 3600 && now <= e.end + 6 * 3600) active = true;
  xSemaphoreGive(mtx);
  return active;
}


// ---------- Live-Timing ----------
static volatile uint32_t liveTestUntil = 0;
static const uint32_t LIVE_INTERVAL_MS = 10000;

struct LiveTarget { bool on = false; String title, code; time_t end = 0; };

// laeuft laut Zeitplan gerade eine MotoGP-Session? (5 min vorher bis 15 min nachher)
static LiveTarget liveTarget() {
  LiveTarget t;
  time_t now = time(nullptr);
  xSemaphoreTake(mtx, portMAX_DELAY);
  for (auto &e : data.calendar)
    for (auto &s : e.sessions)
      if (now >= s.start - 300 && now <= s.end + 900) {
        t.on = true;
        t.title = e.title;
        t.code = s.code;
        t.end = s.end;
      }
  xSemaphoreGive(mtx);
  if (!t.on && (int32_t)(liveTestUntil - millis()) > 0) t.on = true;   // Testmodus
  return t;
}

static String lapsDe(String g) {
  g.replace("Laps", "Runden");
  g.replace("Lap", "Runde");
  return g;
}

static bool loadLive(const LiveTarget &tg) {
  JsonDocument filter, doc(psramAllocator());
  filter["head"] = true;
  filter["rider"] = true;
  String err;
  if (!httpGetJson(String(API) + "v1/timing-gateway/livetiming-lite", doc, filter, err, 15000)) {
    Serial.printf("MotoGP Live: %s\n", err.c_str());
    return false;
  }
  JsonObject h = doc["head"];
  GpLive lv;
  lv.active = true;
  lv.test = tg.title.isEmpty();
  String cat = h["category"] | "";
  String code = h["session_shortname"] | "";
  lv.session = gp_session_name_de(code);
  lv.title = lv.test ? titleCase(h["event_tv_name"] | "") : tg.title;
  lv.finished = String(h["session_status_id"] | "") == "F";
  lv.laps = h["num_laps"] | 0;
  lv.sessEnd = tg.end;
  lv.updated = time(nullptr);
  bool race = code == "RAC" || code == "SPR";
  if (cat != "MotoGP" && !lv.test) {   // Zeitnahme zeigt noch Moto2/Moto3
    lv.session = gp_session_name_de(tg.code);
  } else {
    for (JsonPair kv : doc["rider"].as<JsonObject>()) {
      JsonObject r = kv.value();
      GpLiveRow row;
      row.pos = r["pos"] | 0;
      row.number = String(r["rider_number"] | "0").toInt();
      String first = r["rider_name"] | "";
      row.rider = (first.length() ? first.substring(0, 1) + ". " : String("")) + String(r["rider_shortname"] | "");
      row.bike = r["bike_name"] | "";
      row.pit = r["on_pit"] | false;
      row.color = strtoul(r["color"] | "808080", nullptr, 16);
      String lap = r["lap_time"] | "";
      String gap = r["gap_first"] | "";
      if (row.pos == 1) {
        int l = r["last_lap"] | 0;
        if (race) { row.value = "Runde " + String(l) + (lv.laps ? "/" + String(lv.laps) : ""); lv.lap = l; }
        else row.value = lap;
      } else if (row.pos > 1) {
        row.value = gap.length() && gap != "0.000" ? "+" + lapsDe(gap) : lap;
      } else {
        String st = r["status_name"] | "";
        row.value = st == "CL" || st.isEmpty() ? String("–") : st;
      }
      if (lap.isEmpty() && row.pos > 0 && row.value.isEmpty()) row.value = "–";
      lv.rows.push_back(row);
    }
    std::sort(lv.rows.begin(), lv.rows.end(), [](const GpLiveRow &a, const GpLiveRow &b) {
      if ((a.pos > 0) != (b.pos > 0)) return a.pos > 0;
      return a.pos < b.pos;
    });
  }
  static uint32_t lastLog = 0;
  if (millis() - lastLog > 60000) {
    lastLog = millis();
    Serial.printf("MotoGP Live: %s %s (%s), %u Fahrer%s\n", lv.title.c_str(), lv.session.c_str(), cat.c_str(),
                  (unsigned)lv.rows.size(), lv.finished ? ", beendet" : "");
  }
  xSemaphoreTake(mtx, portMAX_DELAY);
  data.live = lv;
  version++;
  xSemaphoreGive(mtx);
  return true;
}

static void clearLive() {
  xSemaphoreTake(mtx, portMAX_DELAY);
  bool was = data.live.active;
  data.live = GpLive();
  if (was) version++;
  xSemaphoreGive(mtx);
}

void motogp_live_test(uint32_t seconds) { liveTestUntil = millis() + seconds * 1000; }

static void motogpTask(void *) {
  uint32_t nextCal = 0, nextRes = 0, lastLive = 0;
  bool haveCal = false, haveRes = false, wasLive = false;
  for (;;) {
    if (WiFi.status() == WL_CONNECTED && time_valid()) {
      uint32_t now = millis();
      bool setupOk = curSeason.year && catId.length();
      if (!setupOk) {
        setupOk = (curSeason.year || loadSeasons()) && (catId.length() || loadCategory());
        if (!setupOk) { vTaskDelay(pdMS_TO_TICKS(RETRY_MS)); continue; }
      }
      // Live-Timing hat Vorrang: waehrend einer Session alle 10 s, Ergebnisse erst danach
      LiveTarget tg = liveTarget();
      if (tg.on) {
        if (!wasLive || millis() - lastLive >= LIVE_INTERVAL_MS) {
          lastLive = millis();
          loadLive(tg);
        }
        wasLive = true;
        if (haveCal && haveRes) { vTaskDelay(pdMS_TO_TICKS(500)); continue; }
      } else if (wasLive) {
        wasLive = false;
        clearLive();
        nextRes = millis() + 5UL * 60 * 1000;   // Ergebnisse der Session kurz danach holen
      }
      if (!haveCal || (int32_t)(now - nextCal) >= 0) {
        bool ok = loadCalendar();
        haveCal = true;
        nextCal = millis() + (ok ? CAL_INTERVAL_MS : RETRY_MS);
        if (ok) markSuccess();
      }
      if (!haveRes || (int32_t)(millis() - nextRes) >= 0) {
        bool ok = loadResultsAndStandings();
        haveRes = true;
        nextRes = millis() + (ok ? (weekendActive() ? RES_WEEKEND_MS : RES_INTERVAL_MS) : RETRY_MS);
        if (ok) { setError(""); markSuccess(); }
      }
    }
    vTaskDelay(pdMS_TO_TICKS(2000));
  }
}

// ---------- oeffentlich ----------
void motogp_begin() {
  mtx = xSemaphoreCreateMutex();
  xTaskCreatePinnedToCore(motogpTask, "motogp", 16384, nullptr, 1, nullptr, 0);
}

uint32_t motogp_version() { return version; }

bool motogp_relevant() {
  time_t now = time(nullptr);
  if (now < 1700000000) return false;   // Uhrzeit noch unbekannt
  bool rel = false;
  xSemaphoreTake(mtx, portMAX_DELAY);
  if (data.live.active) rel = true;
  for (auto &e : data.calendar)
    if (now >= e.start - 7 * 86400 && now <= e.end + 2 * 86400) rel = true;
  xSemaphoreGive(mtx);
  return rel;
}

void motogp_snapshot(GpData &out) {
  xSemaphoreTake(mtx, portMAX_DELAY);
  out = data;
  if (lastSuccess == 0) {
    out.status = lastError.length() ? "Keine Daten: " + lastError : "Lade MotoGP-Daten …";
  } else {
    struct tm tm;
    localtime_r(&lastSuccess, &tm);
    char buf[40];
    snprintf(buf, sizeof(buf), "Aktualisiert %02d:%02d", tm.tm_hour, tm.tm_min);
    out.status = buf;
    if (lastError.length()) out.status += "  (Fehler: " + lastError + ")";
  }
  xSemaphoreGive(mtx);
}
