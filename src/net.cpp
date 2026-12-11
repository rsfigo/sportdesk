#include "net.h"
#include <WiFi.h>
#include <WiFiManager.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <time.h>
#include <esp_task_wdt.h>
#include "ui.h"
#include "settings.h"
#include "football.h"
#include "motogp.h"

extern const char *reset_reason_de();

static WiFiManager wm;
static uint32_t offlineSince = 0, lastReconnect = 0;
static volatile uint32_t lastAssoc = 0;   // letzte erfolgreiche Anmeldung am Router (wartet evtl. noch auf IP)
static WebServer server(80);
static NetState state = NET_CONNECTING;
static uint32_t connectStart = 0;
// Gespeichertes WLAN nicht erreichbar: warten mit wachsender Pause (1, 2, 4, 8, 10 min), ohne Hotspot und
// ohne Neustart. Der Funk ruht in der Pause (kein Auto-Reconnect, der alle 5 s alle Kanaele absucht).
static bool searching = false;
static uint32_t nextTry = 0, retryDelay = 0;
static const uint32_t RETRY_MIN_MS = 60000, RETRY_MAX_MS = 10UL * 60 * 1000;
static bool servicesStarted = false;

NetState net_state() { return state; }
bool time_valid() { return time(nullptr) > 1700000000; }
String net_ip() { return WiFi.localIP().toString(); }
String net_ssid() { return WiFi.SSID(); }
bool net_wifi_saved() { return wm.getWiFiIsSaved(); }
String net_saved_ssid() { return wm.getWiFiSSID(true); }
int net_rssi() { return WiFi.RSSI(); }

void net_reset_wifi() {
  wm.resetSettings();
  delay(300);
  ESP.restart();
}

// ---------- Einstellungs-Webseite ----------
static String htmlEscape(const String &s) {
  String o;
  for (char c : s) {
    if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;";
    else if (c == '&') o += "&amp;";
    else if (c == '"') o += "&quot;";
    else o += c;
  }
  return o;
}

static const char PAGE_HEAD[] PROGMEM = R"HTML(<!DOCTYPE html><html lang="de"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>SportDesk</title><style>
body{font-family:system-ui,sans-serif;background:#0f121c;color:#eef;margin:0;padding:16px;max-width:560px}
h1{font-size:22px;margin:4px 0 16px}h2{font-size:16px;color:#8c96aa;margin:22px 0 8px;text-transform:uppercase;letter-spacing:.05em}
.card{background:#1e2436;border-radius:10px;padding:14px;margin-bottom:12px}
label{display:block;margin:10px 0 4px}select,input[type=number]{width:100%;padding:8px;border-radius:6px;border:1px solid #39415a;background:#141826;color:#eef;font-size:15px;box-sizing:border-box}
input[type=range]{width:100%}.row{display:flex;gap:10px}.row>div{flex:1}
button{background:#3a6ee8;color:#fff;border:0;border-radius:8px;padding:10px 16px;font-size:15px;margin:6px 6px 0 0;cursor:pointer}
button.warn{background:#c8465a}button.grey{background:#454d66}.ok{background:#1f6b3a;padding:10px;border-radius:8px;margin-bottom:12px}
small{color:#8c96aa}</style></head><body><h1>SportDesk</h1>)HTML";

static void handleRoot() {
  String h = FPSTR(PAGE_HEAD);
  if (server.hasArg("saved")) h += F("<div class='ok'>Gespeichert &#10003;</div>");
  h += F("<form method='POST' action='/save'><h2>Allgemein</h2><div class='card'><label>Zeitzone</label><select name='tz'>");
  for (size_t i = 0; i < TZ_OPTION_COUNT; i++) {
    h += "<option value='" + String(i) + "'" + (cfg.tzName == TZ_OPTIONS[i].name ? " selected" : "") + ">" +
         TZ_OPTIONS[i].name + "</option>";
  }
  h += F("</select><label>Helligkeit: <span id='bv'></span> %</label>");
  h += "<input type='range' name='bri' min='5' max='100' value='" + String(cfg.brightness) +
       "' oninput=\"document.getElementById('bv').textContent=this.value\">";
  h += "<label>Uhr-Bildschirmschoner nach (Minuten ohne Ber&uuml;hrung, 0 = aus)</label><input type='number' name='saver' min='0' max='240' value='" +
       String(cfg.saverMin) + "'><small>Nicht w&auml;hrend MotoGP-Sessions oder Live-Spielen deiner Teams/angehefteten Spiele.</small>";
  h += F("</div><h2>Nachtmodus</h2><div class='card'><label><input type='checkbox' name='night_en'");
  if (cfg.nightEnabled) h += F(" checked");
  h += F("> Nachts dunkler</label><div class='row'><div><label>Von (Uhr)</label>");
  h += "<input type='number' name='night_s' min='0' max='23' value='" + String(cfg.nightStart) + "'></div>";
  h += "<div><label>Bis (Uhr)</label><input type='number' name='night_e' min='0' max='23' value='" + String(cfg.nightEnd) + "'></div></div>";
  h += "<label>Helligkeit nachts (%)</label><input type='number' name='night_b' min='0' max='100' value='" + String(cfg.nightBrightness) + "'>";
  h += F("<small>0 % = Display aus</small></div><button type='submit'>Speichern</button></form>");
  h += football_web_section();

  h += F("<h2>Ger&auml;t</h2><div class='card'>");
  h += "WLAN: " + htmlEscape(net_ssid()) + " (" + String(net_rssi()) + " dBm)<br>IP: " + net_ip() +
       "<br>Freier Speicher: " + String(ESP.getFreeHeap() / 1024) + " KB intern, " + String(ESP.getFreePsram() / 1024) + " KB PSRAM" +
       "<br>Laufzeit: " + String(millis() / 3600000) + " h " + String((millis() / 60000) % 60) + " min, letzter Neustart: " +
       reset_reason_de();
  h += F("<br><form method='POST' action='/calibrate' style='display:inline'><button class='grey'>Touch kalibrieren</button></form>"
         "<form method='POST' action='/restart' style='display:inline'><button class='grey'>Neustart</button></form>"
         "<form method='POST' action='/wifireset' style='display:inline' onsubmit=\"return confirm('WLAN-Daten wirklich l\\u00f6schen? Danach musst du das WLAN neu einrichten.')\">"
         "<button class='warn'>WLAN zur&uuml;cksetzen</button></form></div>");
  h += F("<h2>Firmware</h2><div class='card'>Version: " __DATE__ " " __TIME__ "<br><small>Updates per USB vom PC.</small></div>");
  h += F("<script>document.getElementById('bv').textContent=document.querySelector('[name=bri]').value</script></body></html>");
  server.send(200, "text/html; charset=utf-8", h);
}

static void redirectHome(const char *query = "") {
  server.sendHeader("Location", String("/") + query);
  server.send(303);
}

static void handleSave() {
  int tzi = server.arg("tz").toInt();
  if (tzi >= 0 && (size_t)tzi < TZ_OPTION_COUNT) {
    cfg.tzName = TZ_OPTIONS[tzi].name;
    cfg.tz = TZ_OPTIONS[tzi].posix;
  }
  cfg.brightness = constrain(server.arg("bri").toInt(), 5, 100);
  cfg.saverMin = constrain(server.arg("saver").toInt(), 0, 240);
  cfg.nightEnabled = server.hasArg("night_en");
  cfg.nightStart = constrain(server.arg("night_s").toInt(), 0, 23);
  cfg.nightEnd = constrain(server.arg("night_e").toInt(), 0, 23);
  cfg.nightBrightness = constrain(server.arg("night_b").toInt(), 0, 100);
  settings_save();
  g_settingsChanged = true;
  redirectHome("?saved=1");
}

static void startServices() {
  if (servicesStarted) return;
  servicesStarted = true;
  configTzTime(cfg.tz.c_str(), "pool.ntp.org", "time.cloudflare.com");
  if (MDNS.begin(HOSTNAME)) MDNS.addService("http", "tcp", 80);
  server.on("/", HTTP_GET, handleRoot);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/calibrate", HTTP_POST, [] { g_requestCalibration = true; redirectHome(); });
  server.on("/restart", HTTP_POST, [] { redirectHome(); delay(300); ESP.restart(); });
  server.on("/wifireset", HTTP_POST, [] {
    server.send(200, "text/html; charset=utf-8",
                "WLAN-Daten gel&ouml;scht. Verbinde dich mit dem Hotspot <b>" AP_NAME "</b>.");
    delay(500);
    net_reset_wifi();
  });
  server.on("/livetest", HTTP_GET, [] {   // Live-Ansicht 3 min mit den Daten der letzten Session zeigen
    motogp_live_test(180);
    server.send(200, "text/html; charset=utf-8", "Live-Test l&auml;uft 3 Minuten (MotoGP-Modus, Tab LIVE).");
  });
  football_web_routes(server);
  server.onNotFound([] { server.send(404, "text/plain", "Nicht gefunden"); });
  server.begin();
  Serial.printf("Online: %s  IP %s  -> http://%s.local\n", net_ssid().c_str(), net_ip().c_str(), HOSTNAME);
}

static void wifiTune();
static inline void wifiTuneFwd() { wifiTune(); }
static uint32_t portalRetry = 0;

uint32_t net_retry_in() {
  if (state != NET_OFFLINE || !searching) return 0;
  int32_t left = (int32_t)(nextTry - millis());
  return left > 0 ? (uint32_t)left / 1000 : 0;
}

// Verbindungsversuch gescheitert: Funk ruhen lassen, spaeter erneut
static void backoff(const char *why) {
  retryDelay = retryDelay ? min(retryDelay * 2, RETRY_MAX_MS) : RETRY_MIN_MS;
  nextTry = millis() + retryDelay;
  searching = true;
  WiFi.setAutoReconnect(false);
  WiFi.disconnect();
  state = NET_OFFLINE;
  Serial.printf("WLAN \"%s\" %s - neuer Versuch in %lu min\n", wm.getWiFiSSID(true).c_str(), why,
                (unsigned long)(retryDelay / 60000));
}

static void tryConnect() {
  WiFi.mode(WIFI_STA);
  wifiTuneFwd();
  WiFi.setAutoReconnect(true);
  WiFi.begin();
  connectStart = millis();
  state = NET_CONNECTING;
}

static void startPortal() {
  Serial.println("Starte WLAN-Einrichtung (Hotspot " AP_NAME ")");
  // WiFiManager blockiert beim Scannen/Verbinden laenger als der Watchdog erlaubt -> solange abmelden
  esp_task_wdt_delete(NULL);
  portalRetry = millis();
  wm.setConnectTimeout(30);
  wm.setConfigPortalBlocking(false);
  wm.setTitle("SportDesk");
  wm.setShowInfoUpdate(false);
  wm.startConfigPortal(AP_NAME);
  state = NET_PORTAL;
}

// Fuer schwachen Empfang: kein Modem-Sleep, volle Sendeleistung, staerksten Access Point waehlen
static void wifiTune() {
  WiFi.setSleep(false);
  WiFi.setTxPower(WIFI_POWER_19_5dBm);
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
}

static const char *discReasonDe(uint8_t r) {
  switch (r) {
    case 201: return "Netz nicht gefunden";
    case 202: return "Anmeldung abgelehnt";
    case 15: case 204: return "Passwort/Handshake-Zeitueberschreitung";
    case 2: return "Anmeldung abgelaufen";
    case 200: return "Beacon-Timeout (Signal zu schwach)";
    case 203: return "Zuordnung fehlgeschlagen";
    case 205: return "Verbindung fehlgeschlagen";
    case 8: return "vom Geraet getrennt";
    default: return "";
  }
}

void net_start_portal() {
  if (state == NET_PORTAL) return;
  searching = false;
  WiFi.setAutoReconnect(false);
  WiFi.disconnect();
  delay(100);
  startPortal();
}

void net_stop_portal() {
  if (state != NET_PORTAL || !wm.getWiFiIsSaved()) return;
  wm.stopConfigPortal();
  WiFi.softAPdisconnect(true);
  if (esp_task_wdt_status(NULL) != ESP_OK) esp_task_wdt_add(NULL);
  retryDelay = 0;
  tryConnect();
}

void net_begin() {
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(HOSTNAME);
  WiFi.setAutoReconnect(true);
  wifiTune();
  WiFi.onEvent([](arduino_event_id_t ev, arduino_event_info_t info) {
    static uint32_t last = 0;
    if (millis() - last < 3000) return;   // nicht fluten
    last = millis();
    uint8_t r = info.wifi_sta_disconnected.reason;
    Serial.printf("WLAN getrennt: Grund %u %s (RSSI %d)\n", r, discReasonDe(r), info.wifi_sta_disconnected.rssi);
  }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  WiFi.onEvent([](arduino_event_id_t, arduino_event_info_t info) {
    lastAssoc = millis();
    Serial.printf("WLAN verbunden (Kanal %u), warte auf IP-Adresse ...\n", info.wifi_sta_connected.channel);
  }, ARDUINO_EVENT_WIFI_STA_CONNECTED);
  WiFi.onEvent([](arduino_event_id_t, arduino_event_info_t) {
    Serial.printf("WLAN: IP %s, Signal %d dBm\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
  }, ARDUINO_EVENT_WIFI_STA_GOT_IP);
  if (!wm.getWiFiIsSaved()) {
    startPortal();
    return;
  }
  WiFi.begin();
  connectStart = millis();
  state = NET_CONNECTING;
  Serial.println("Verbinde mit gespeichertem WLAN ...");
}

void net_loop() {
  switch (state) {
    case NET_CONNECTING:
      if (WiFi.status() == WL_CONNECTED) {
        searching = false;
        retryDelay = 0;
        state = NET_ONLINE;
        startServices();
      } else if (millis() - connectStart > 45000) {
        if (wm.getWiFiIsSaved()) backoff("nicht erreichbar");
        else startPortal();
      }
      break;
    case NET_PORTAL:
      if (wm.process() || WiFi.status() == WL_CONNECTED) {
        if (wm.getConfigPortalActive()) wm.stopConfigPortal();
        WiFi.mode(WIFI_STA);
        esp_task_wdt_add(NULL);
        state = NET_ONLINE;
        startServices();
      } else if (wm.getWiFiIsSaved() && WiFi.softAPgetStationNum() == 0 && millis() - portalRetry > 90000) {
        // gespeichertes WLAN war nicht erreichbar (z.B. Router-Neustart): regelmaessig neu versuchen, solange
        // niemand mit dem Einrichtungs-Hotspot verbunden ist. Hotspot dafuer kurz aus, er teilt sich das Funkmodul.
        Serial.printf("WLAN: neuer Versuch mit \"%s\" (Hotspot kurz aus)\n", wm.getWiFiSSID(true).c_str());
        wm.stopConfigPortal();
        WiFi.softAPdisconnect(true);
        if (esp_task_wdt_status(NULL) != ESP_OK) esp_task_wdt_add(NULL);
        tryConnect();
      }
      break;
    case NET_ONLINE:
      server.handleClient();
      if (WiFi.status() != WL_CONNECTED) {
        state = NET_OFFLINE;
        offlineSince = lastReconnect = millis();
        Serial.println("WLAN-Verbindung verloren");
      }
      break;
    case NET_OFFLINE:
      if (WiFi.status() == WL_CONNECTED) {
        searching = false;
        retryDelay = 0;
        WiFi.setAutoReconnect(true);
        state = NET_ONLINE;
        if (!servicesStarted) startServices();
        Serial.println("WLAN wieder verbunden");
      } else if (searching) {
        if ((int32_t)(millis() - nextTry) >= 0) {
          Serial.printf("WLAN: neuer Versuch mit \"%s\"\n", wm.getWiFiSSID(true).c_str());
          tryConnect();
        }
      } else if (millis() - offlineSince > 15UL * 60 * 1000) {
        // frueher: Neustart. Jetzt ohne Neustart in die ruhigen Versuche mit Pause wechseln
        backoff("seit 15 min weg");
      } else if (millis() - lastReconnect > 60000 && millis() - lastAssoc > 60000) {   // Auto-Reconnect haengt manchmal: selbst anstossen (nicht waehrend er noch auf die IP wartet)
        lastReconnect = millis();
        Serial.println("WLAN: neuer Verbindungsversuch");
        WiFi.disconnect();
        WiFi.begin();
      }
      break;
  }
}
