#include "store.h"
#include <FS.h>
#include <LittleFS.h>
#include <esp_heap_caps.h>
#include <mbedtls/base64.h>
#include <vector>
#include "pclink.h"

static bool ok = false;
static uint32_t ver = 1;
static std::vector<void (*)(const char *)> listeners;

uint32_t store_crc32(const uint8_t *d, size_t n, uint32_t crc) {
  crc = ~crc;
  for (size_t i = 0; i < n; i++) {
    crc ^= d[i];
    for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
  }
  return ~crc;
}

// erlaubte Pfade: /lay/<name>.json, /fonts/<name>.ttf - keine Unterordner, kein ".."
static bool safePath(const char *p) {
  String s = p;
  bool lay = s.startsWith("/lay/") && s.endsWith(".json");
  bool font = s.startsWith("/fonts/") && s.endsWith(".ttf");
  if (!lay && !font) return false;
  if (s.indexOf("..") >= 0 || s.length() > 60) return false;
  String name = s.substring(s.indexOf('/', 1) + 1);
  if (name.indexOf('/') >= 0 || name.length() < 6) return false;
  for (char c : name) if (!(isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.')) return false;
  return true;
}

static void changed(const char *path) {
  ver++;
  for (auto fn : listeners) fn(path);
}

bool store_ok() { return ok; }
uint32_t store_version() { return ver; }
void store_on_change(void (*fn)(const char *path)) { listeners.push_back(fn); }
bool store_exists(const char *path) { return ok && LittleFS.exists(path); }

bool store_read(const char *path, String &out) {
  if (!ok) return false;
  File f = LittleFS.open(path, "r");
  if (!f) return false;
  out = f.readString();
  f.close();
  return true;
}

uint8_t *store_read_bin(const char *path, size_t &len) {
  len = 0;
  if (!ok) return nullptr;
  File f = LittleFS.open(path, "r");
  if (!f) return nullptr;
  len = f.size();
  uint8_t *d = (uint8_t *)heap_caps_malloc(len ? len : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (d && f.read(d, len) != len) { heap_caps_free(d); d = nullptr; }
  f.close();
  return d;
}

bool store_write(const char *path, const String &data) {
  if (!ok) return false;
  String tmp = String(path) + ".tmp";
  File f = LittleFS.open(tmp, "w");
  if (!f) return false;
  size_t n = f.print(data);
  f.close();
  if (n != data.length()) { LittleFS.remove(tmp); return false; }
  LittleFS.remove(path);
  return LittleFS.rename(tmp, path);
}

// ---------- Uebertragung vom PC ----------
// {"t":"fput","p":"/lay/x.json","i":0,"n":12,"size":20480,"crc":123456,"d":"<base64>"}
// Antwort nach dem letzten Stueck: {"t":"fput_ok","p":..} oder {"t":"fput_err","p":..,"e":"..."}
// Ein fehlendes/doppeltes Stueck -> {"t":"fput_err",...,"i":erwartet} - der PC sendet ab dort erneut.
static struct {
  String path;
  File f;
  uint16_t next = 0, n = 0;
  uint32_t size = 0, crc = 0, got = 0, runCrc = 0;
  uint32_t lastAt = 0;
} up;

static void reply(const char *t, const String &path, const String &e = "", int i = -1) {
  JsonDocument d;
  d["t"] = t;
  d["p"] = path;
  if (e.length()) d["e"] = e;
  if (i >= 0) d["i"] = i;
  String s;
  serializeJson(d, s);
  pclink_send_json(s);
}

static void abortUpload(const char *why) {
  if (up.f) up.f.close();
  if (up.path.length()) {
    LittleFS.remove(up.path + ".part");
    Serial.printf("Datei %s abgebrochen: %s\n", up.path.c_str(), why);
  }
  up.path = "";
  up.next = up.n = 0;
}

static void onPut(JsonObjectConst m) {
  const char *p = m["p"] | "";
  int i = m["i"] | -1, n = m["n"] | 0;
  if (!ok) { reply("fput_err", p, "kein Speicher"); return; }
  if (!safePath(p) || n <= 0 || i < 0 || i >= n) { reply("fput_err", p, "ungueltig"); return; }
  if (i == 0) {
    abortUpload("neu begonnen");
    uint32_t size = m["size"] | 0;
    size_t freeB = LittleFS.totalBytes() - LittleFS.usedBytes();
    if (size > 600 * 1024 || size + 8192 > freeB + (LittleFS.exists(p) ? LittleFS.open(p).size() : 0)) {
      reply("fput_err", p, "zu gross / kein Platz");
      return;
    }
    up.path = p;
    up.f = LittleFS.open(String(p) + ".part", "w");
    if (!up.f) { reply("fput_err", p, "Datei"); up.path = ""; return; }
    up.n = n;
    up.size = size;
    up.crc = m["crc"].as<uint32_t>();
    up.got = 0;
    up.runCrc = 0;
    up.next = 0;
  }
  if (up.path != p) { reply("fput_err", p, "nicht begonnen", 0); return; }
  if (i != up.next) { reply("fput_err", p, "Stueck fehlt", up.next); return; }
  const char *d = m["d"] | "";
  size_t dl = strlen(d);
  static uint8_t *buf = nullptr;
  static size_t bufCap = 0;
  size_t need = dl / 4 * 3 + 4;
  if (need > bufCap) {
    if (buf) heap_caps_free(buf);
    buf = (uint8_t *)heap_caps_malloc(need, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    bufCap = buf ? need : 0;
  }
  size_t olen = 0;
  if (!buf || mbedtls_base64_decode(buf, bufCap, &olen, (const unsigned char *)d, dl) != 0) {
    abortUpload("base64");
    reply("fput_err", p, "base64");
    return;
  }
  if (up.f.write(buf, olen) != olen) { abortUpload("schreiben"); reply("fput_err", p, "schreiben"); return; }
  up.runCrc = store_crc32(buf, olen, up.runCrc);
  up.got += olen;
  up.next++;
  up.lastAt = millis();
  if (up.next < up.n) return;
  up.f.close();
  String path = up.path;
  if (up.got != up.size || up.runCrc != up.crc) {
    abortUpload("Pruefsumme");
    reply("fput_err", path, "Pruefsumme");
    return;
  }
  LittleFS.remove(path);
  if (!LittleFS.rename(path + ".part", path)) { abortUpload("umbenennen"); reply("fput_err", path, "umbenennen"); return; }
  up.path = "";
  Serial.printf("Datei empfangen: %s (%u Bytes)\n", path.c_str(), (unsigned)up.got);
  reply("fput_ok", path);
  changed(path.c_str());
}

// {"t":"fdel","p":"/lay/x.json"}
static void onDel(JsonObjectConst m) {
  const char *p = m["p"] | "";
  if (!ok || !safePath(p)) return;
  if (LittleFS.remove(p)) {
    Serial.printf("Datei geloescht: %s\n", p);
    changed(p);
  }
  reply("fdel_ok", p);
}

// {"t":"fls"} -> {"t":"fls","files":[["/lay/a.json",1234,crc],...],"free":..,"total":..}
static void listDir(const char *dir, JsonArray arr) {
  File d = LittleFS.open(dir);
  if (!d || !d.isDirectory()) return;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    String name = String(dir) + "/" + f.name();
    if (name.endsWith(".part") || name.endsWith(".tmp")) { f.close(); continue; }
    uint32_t crc = 0;
    uint8_t b[512];
    size_t n;
    while ((n = f.read(b, sizeof b)) > 0) crc = store_crc32(b, n, crc);
    JsonArray e = arr.add<JsonArray>();
    e.add(name);
    e.add((uint32_t)f.size());
    e.add(crc);
    f.close();
  }
}

static void onList(JsonObjectConst) {
  JsonDocument d;
  d["t"] = "fls";
  JsonArray a = d["files"].to<JsonArray>();
  if (ok) {
    listDir("/lay", a);
    listDir("/fonts", a);
    d["free"] = (uint32_t)(LittleFS.totalBytes() - LittleFS.usedBytes());
    d["total"] = (uint32_t)LittleFS.totalBytes();
  }
  d["ok"] = ok;
  String s;
  serializeJson(d, s);
  pclink_send_json(s);
}

// {"t":"fget","p":"/lay/x.json"} -> Stuecke {"t":"fget","p":..,"i":..,"n":..,"size":..,"crc":..,"d":..}
static void onGet(JsonObjectConst m) {
  const char *p = m["p"] | "";
  if (!ok || !safePath(p)) { reply("fget_err", p, "ungueltig"); return; }
  size_t len = 0;
  uint8_t *data = store_read_bin(p, len);
  if (!data) { reply("fget_err", p, "fehlt"); return; }
  uint32_t crc = store_crc32(data, len);
  const size_t CH = 2048;
  int n = (len + CH - 1) / CH;
  if (!n) n = 1;
  static char b64[CH * 4 / 3 + 8];
  for (int i = 0; i < n; i++) {
    size_t off = i * CH, cl = len - off < CH ? len - off : CH;
    size_t ol = 0;
    mbedtls_base64_encode((unsigned char *)b64, sizeof b64, &ol, data + off, cl);
    b64[ol] = 0;
    Serial.printf("#J{\"t\":\"fget\",\"p\":\"%s\",\"i\":%d,\"n\":%d,\"size\":%u,\"crc\":%lu,\"d\":\"%s\"}\n", p, i, n,
                  (unsigned)len, (unsigned long)crc, b64);
  }
  heap_caps_free(data);
}

void store_begin() {
  ok = LittleFS.begin(true, "/fs", 6, "spiffs");
  if (!ok) {
    Serial.println("Speicher (LittleFS) nicht verfuegbar - Layouts werden nicht gespeichert");
  } else {
    if (!LittleFS.exists("/lay")) LittleFS.mkdir("/lay");
    if (!LittleFS.exists("/fonts")) LittleFS.mkdir("/fonts");
    // Reste abgebrochener Uebertragungen entfernen
    for (const char *dir : {"/lay", "/fonts"}) {
      std::vector<String> junk;
      File d = LittleFS.open(dir);
      for (File f = d.openNextFile(); f; f = d.openNextFile()) {
        String n = f.name();
        if (n.endsWith(".part") || n.endsWith(".tmp")) junk.push_back(String(dir) + "/" + n);
        f.close();
      }
      for (auto &j : junk) LittleFS.remove(j);
    }
    Serial.printf("Speicher: %u von %u KB frei\n", (unsigned)((LittleFS.totalBytes() - LittleFS.usedBytes()) / 1024),
                  (unsigned)(LittleFS.totalBytes() / 1024));
  }
  pclink_on("fput", onPut);
  pclink_on("fdel", onDel);
  pclink_on("fls", onList);
  pclink_on("fget", onGet);
}
