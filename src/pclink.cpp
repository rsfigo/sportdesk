#include "pclink.h"
extern const char *reset_reason_de();
#include "claude_alert.h"
#include <sys/time.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <esp_heap_caps.h>
#include <mbedtls/base64.h>
#include <hal/usb_serial_jtag_ll.h>
#include "httpjson.h"
#include "football_notify.h"

static const uint32_t HB_TIMEOUT_MS = 6000;
static const size_t PCL_LINE_MAX = 12 * 1024;

static char *lineBuf = nullptr;
static size_t lineLen = 0;
static bool lineOverflow = false;

static uint32_t lastHb = 0;
static uint32_t ver = 0;
static PcMedia media;
static PcSys sys;

struct Handler { const char *type; PcHandler fn; };
static std::vector<Handler> handlers;

// ---------- Bilder (RGB565, vom PC) ----------
struct Img {
  uint32_t id = 0;
  lv_image_dsc_t dsc{};
  uint8_t *data = nullptr;
  uint16_t chunks = 0, got = 0;
  bool done = false;
  uint32_t used = 0;          // millis() der letzten Abfrage (LRU)
};
static std::vector<Img *> imgs;
struct PendingFree { uint8_t *data; Img *img; uint32_t at; };
static std::vector<PendingFree> pendingFree;
static const size_t IMG_MAX = 10;

static void freeLater(Img *im) {
#if LV_CACHE_DEF_SIZE > 0
  lv_image_cache_drop(&im->dsc);
#endif
  pendingFree.push_back({im->data, im, millis()});
}

static void processPendingFree() {
  for (size_t i = 0; i < pendingFree.size();) {
    if (millis() - pendingFree[i].at > 3000) {   // UI hatte genug Zeit, die neue Quelle zu setzen
      heap_caps_free(pendingFree[i].data);
      delete pendingFree[i].img;
      pendingFree.erase(pendingFree.begin() + i);
    } else {
      i++;
    }
  }
}

static Img *findImg(uint32_t id) {
  for (auto *im : imgs) if (im->id == id) return im;
  return nullptr;
}

const lv_image_dsc_t *pclink_image(uint32_t id) {
  if (!id) return nullptr;
  Img *im = findImg(id);
  if (!im || !im->done) return nullptr;
  im->used = millis();
  return &im->dsc;
}

static void onImage(JsonObjectConst m) {
  uint32_t id = m["id"] | 0;
  int w = m["w"] | 0, h = m["h"] | 0, i = m["i"] | 0, n = m["n"] | 0;
  const char *d = m["d"] | "";
  if (!id || w <= 0 || h <= 0 || w > 200 || h > 200 || n <= 0 || i >= n) return;
  size_t size = (size_t)w * h * 2;
  Img *im = findImg(id);
  if (im && im->done) return;   // schon vollstaendig
  if (!im) {
    if (i != 0) return;          // Anfang verpasst
    // Platz schaffen: am laengsten nicht benutztes Bild verwerfen
    while (imgs.size() >= IMG_MAX) {
      size_t old = 0;
      for (size_t k = 1; k < imgs.size(); k++) if (imgs[k]->used < imgs[old]->used) old = k;
      freeLater(imgs[old]);
      imgs.erase(imgs.begin() + old);
    }
    im = new Img();
    im->id = id;
    im->data = (uint8_t *)heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!im->data) { delete im; return; }
    im->chunks = n;
    im->used = millis();
    im->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    im->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    im->dsc.header.w = w;
    im->dsc.header.h = h;
    im->dsc.header.stride = w * 2;
    im->dsc.data_size = size;
    im->dsc.data = im->data;
    imgs.push_back(im);
  }
  if (i == 0 && im->got) im->got = 0;   // PC sendet ein unvollstaendiges Bild erneut: von vorn
  if (i != im->got) return;   // Stueck fehlt -> Bild bleibt unvollstaendig, wird per "img_need" neu angefordert
  size_t chunkBytes = (size + n - 1) / n;
  size_t off = (size_t)i * chunkBytes;
  size_t olen = 0;
  if (off >= size ||
      mbedtls_base64_decode(im->data + off, size - off, &olen, (const unsigned char *)d, strlen(d)) != 0) {
    return;
  }
  im->got++;
  if (im->got == im->chunks) {
    im->done = true;
    ver++;
  }
}

// ---------- Nachrichten ----------
uint32_t PcMedia::posNow() const {
  if (!playing) return posMs;
  uint32_t p = posMs + (millis() - posAt);
  return durMs && p > durMs ? durMs : p;
}

static void onMedia(JsonObjectConst m) {
  String st = m["st"] | "none";
  media.active = st != "none";
  media.playing = st == "play";
  media.title = m["ti"] | "";
  media.artist = m["ar"] | "";
  media.album = m["al"] | "";
  media.app = m["app"] | "";
  media.posMs = m["pos"] | 0;
  media.durMs = m["dur"] | 0;
  media.posAt = millis();
  media.coverId = m["cv"] | 0;
  ver++;
}

static void onSys(JsonObjectConst m) {
  sys.valid = true;
  sys.cpu = m["cpu"] | -1.0f;
  sys.cpuTemp = m["ct"] | -1.0f;
  sys.gpu = m["gpu"] | -1.0f;
  sys.gpuTemp = m["gt"] | -1.0f;
  sys.vramUsed = m["vu"] | -1.0f;
  sys.vramTotal = m["vt"] | -1.0f;
  sys.ramUsed = m["ru"] | 0.0f;
  sys.ramTotal = m["rt"] | 0.0f;
  sys.down = m["dn"] | 0.0f;
  sys.up = m["upl"] | 0.0f;
  sys.window = m["win"] | "";
  sys.process = m["proc"] | "";
  sys.uptimeS = m["upt"] | 0;
  sys.internet = m["inet"] | -1;
  if (m["gpun"].is<const char *>()) sys.gpuName = m["gpun"].as<const char *>();
  if (m["cpun"].is<const char *>()) sys.cpuName = m["cpun"].as<const char *>();
  sys.disks.clear();
  for (JsonArrayConst d : m["dk"].as<JsonArrayConst>()) {
    sys.disks.push_back({d[0] | "", d[1] | 0.0f, d[2] | 0.0f});
  }
  memmove(sys.netHist, sys.netHist + 1, sizeof(float) * 29);
  memmove(sys.netHistUp, sys.netHistUp + 1, sizeof(float) * 29);
  sys.netHist[29] = sys.down;
  sys.netHistUp[29] = sys.up;
  sys.at = millis();
  ver++;
}

static String pcName, pcOs;   // vom PC gemeldeter Name und Betriebssystem

static void dispatch(char *json) {
  static JsonDocument *doc = nullptr;
  if (!doc) doc = new JsonDocument(psramAllocator());
  doc->clear();
  if (deserializeJson(*doc, json)) return;
  JsonObjectConst m = doc->as<JsonObjectConst>();
  const char *t = m["t"] | "";
  bool wasConnected = pclink_connected();
  lastHb = millis();   // jede Nachricht zaehlt als Lebenszeichen
  if (!wasConnected) {
    ver++;
    Serial.println("PC verbunden");
    // mit Grund des letzten Neustarts und Laufzeit: pclink schreibt beides ins Log (Fehlersuche bei Neustarts)
    pclink_send_json(String("{\"t\":\"hello\",\"fw\":\"" __DATE__ " " __TIME__ "\",\"rr\":\"") +
                     reset_reason_de() + "\",\"up\":" + String(millis() / 1000) + "}");
  }
  if (!strcmp(t, "media")) onMedia(m);
  else if (!strcmp(t, "sys")) onSys(m);
  else if (!strcmp(t, "img")) onImage(m);
  else if (!strcmp(t, "hb")) {}
  else if (!strcmp(t, "time")) {   // {"t":"time","ts":1765450000} - Uhrzeit vom PC, falls (noch) kein NTP
    time_t ts = (time_t)(m["ts"] | 0.0);
    time_t now = time(nullptr);
    if (ts > 1700000000 && (now < 1700000000 || llabs((long long)(ts - now)) > 5)) {
      struct timeval tv = {ts, 0};
      settimeofday(&tv, nullptr);
      Serial.println("Uhrzeit vom PC uebernommen");
      ver++;
    }
  }
  else if (!strcmp(t, "pc")) {   // {"t":"pc","name":"MacBook","os":"mac"} nach jedem Verbinden
    pcName = String(m["name"] | "");
    pcOs = String(m["os"] | "");
    ver++;
  }
  else {
    for (auto &h : handlers) if (!strcmp(h.type, t)) h.fn(m);
  }
}

// ---------- Diagnosebefehle (Klartext) ----------
static void textCommand(String line) {
  line.trim();
  if (line.startsWith("tx ")) {
    esp_err_t e = esp_wifi_set_max_tx_power(line.substring(3).toInt());
    int8_t p = 0;
    esp_wifi_get_max_tx_power(&p);
    Serial.printf("CMD tx (%s), jetzt %.1f dBm\n", esp_err_to_name(e), p / 4.0);
  } else if (line.startsWith("proto ")) {
    String m = line.substring(6);
    uint8_t pr = m == "b" ? WIFI_PROTOCOL_11B : m == "bg" ? (WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G)
                                                         : (WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N);
    esp_err_t e = esp_wifi_set_protocol(WIFI_IF_STA, pr);
    Serial.printf("CMD proto %s (%s) - verbinde neu\n", m.c_str(), esp_err_to_name(e));
    WiFi.disconnect(false);
    WiFi.begin();
  } else if (line == "fbdemo") {
    Serial.println("CMD fbdemo: simuliertes Spiel startet");
    fbnotify_demo_start();
  } else if (line.startsWith("cldemo")) {
    Serial.println("CMD cldemo");
    clalert_demo(line.substring(6).length() ? line.substring(7) : String("done"));
  } else if (line == "rssi") {
    Serial.printf("CMD rssi %d dBm\n", WiFi.RSSI());
  }
}

// ---------- USB-Empfang entklemmen ----------
// Schickt der PC Daten, waehrend das Geraet noch startet, liegen sie im Hardware-FIFO, bevor der
// Empfangs-Interrupt eingerichtet ist. Der Interrupt kommt dann nie, der FIFO bleibt voll und der PC kann
// nichts mehr senden (Write timeout) - bis zum naechsten Flashen. Erkennung: FIFO hat Daten, aber in
// den Empfangspuffer kommt seit 2 s nichts. Dann FIFO von Hand leeren (veraltete Daten, werden verworfen).
static void rxUnstick() {
  static uint32_t lastCheck = 0, lastRx = 0;
  static uint8_t stuck = 0;
  uint32_t now = millis();
  if (Serial.available()) { lastRx = now; stuck = 0; return; }
  if (now - lastCheck < 1000) return;
  lastCheck = now;
  if (!usb_serial_jtag_ll_rxfifo_data_available() || now - lastRx < 2000) { stuck = 0; return; }
  if (++stuck < 2) return;   // zweimal hintereinander gesehen
  stuck = 0;
  usb_serial_jtag_ll_disable_intr_mask(USB_SERIAL_JTAG_INTR_SERIAL_OUT_RECV_PKT);
  uint8_t tmp[64];
  uint32_t dropped = 0;
  for (int i = 0; i < 64 && usb_serial_jtag_ll_rxfifo_data_available(); i++) dropped += usb_serial_jtag_ll_read_rxfifo(tmp, sizeof(tmp));
  usb_serial_jtag_ll_clr_intsts_mask(USB_SERIAL_JTAG_INTR_SERIAL_OUT_RECV_PKT);
  usb_serial_jtag_ll_ena_intr_mask(USB_SERIAL_JTAG_INTR_SERIAL_OUT_RECV_PKT);
  lineLen = 0;
  lineOverflow = false;
  Serial.printf("USB-Empfang war blockiert - %u Bytes verworfen\n", (unsigned)dropped);
}

// ---------- oeffentlich ----------
void pclink_begin() {
  lineBuf = (char *)heap_caps_malloc(PCL_LINE_MAX + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

// Cover der laufenden Musik fehlt oder ist unvollstaendig -> beim PC nachfordern (hoechstens alle 2 s)
static void requestMissingCover() {
  static uint32_t lastAsk = 0, askedId = 0, since = 0;
  uint32_t id = media.active ? media.coverId : 0;
  Img *im = id ? findImg(id) : nullptr;
  if (!id || (im && im->done) || !pclink_connected()) { since = 0; return; }
  if (!since || askedId != id) { since = millis(); askedId = id; lastAsk = 0; return; }
  if (millis() - since < 1500 || millis() - lastAsk < 2000) return;   // erst normal ankommen lassen
  lastAsk = millis();
  Serial.printf("#J{\"t\":\"img_need\",\"id\":%lu}\n", (unsigned long)id);
}

void pclink_loop() {
  if (!lineBuf) return;
  rxUnstick();
  requestMissingCover();
  // begrenzt pro Durchlauf, damit die Oberflaeche fluessig bleibt
  for (int budget = 16384; budget > 0 && Serial.available(); budget--) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (lineLen && !lineOverflow) {
        lineBuf[lineLen] = 0;
        if (lineLen > 2 && lineBuf[0] == '#' && lineBuf[1] == 'J') dispatch(lineBuf + 2);
        else textCommand(String(lineBuf));
      }
      lineLen = 0;
      lineOverflow = false;
    } else if (lineLen < PCL_LINE_MAX) {
      lineBuf[lineLen++] = c;
    } else {
      lineOverflow = true;
    }
  }
  processPendingFree();
  static bool lastConn = false;
  bool conn = pclink_connected();
  if (conn != lastConn) {
    lastConn = conn;
    ver++;
    if (!conn) {
      Serial.println("PC getrennt");
      media = PcMedia();
      sys = PcSys();
    }
  }
}

bool pclink_connected() { return lastHb && millis() - lastHb < HB_TIMEOUT_MS; }

String pclink_pc_name() { return pclink_connected() ? pcName : String(""); }
String pclink_pc_os() { return pclink_connected() ? pcOs : String(""); }
uint32_t pclink_version() { return ver; }
const PcMedia &pclink_media() { return media; }
const PcSys &pclink_sys() { return sys; }

void pclink_send_json(const String &json) {
  Serial.print("#J");
  Serial.println(json);
}

void pclink_send_cmd(const char *action) {
  pclink_send_json(String("{\"t\":\"cmd\",\"a\":\"") + action + "\"}");
}

void pclink_on(const char *type, PcHandler h) { handlers.push_back({type, h}); }
