#include "httpjson.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <esp_heap_caps.h>
#include "ca_certs.h"
#include <esp_task_wdt.h>

// Wird aus loop() (Webseite) aufgerufen, muss der Watchdog waehrend langer Abrufe gefuettert werden
static inline void feedWdt() {
  if (esp_task_wdt_status(NULL) == ESP_OK) esp_task_wdt_reset();
}

static SemaphoreHandle_t netMtx = nullptr;

namespace {
struct PsramAlloc : ArduinoJson::Allocator {
  void *allocate(size_t n) override { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
  void deallocate(void *p) override { heap_caps_free(p); }
  void *reallocate(void *p, size_t n) override { return heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
};
}

ArduinoJson::Allocator *psramAllocator() {
  static PsramAlloc a;
  return &a;
}

bool httpGetJson(const String &url, JsonDocument &doc, JsonDocument &filter, String &err, uint32_t timeoutMs) {
  if (!netMtx) netMtx = xSemaphoreCreateMutex();
  while (xSemaphoreTake(netMtx, pdMS_TO_TICKS(1000)) != pdTRUE) feedWdt();
  feedWdt();

  bool https = url.startsWith("https://");
  WiFiClient plain;
  WiFiClientSecure secure;
  if (https) {
    if (url.indexOf("pulselive.com/") > 0) secure.setCACert(CA_MOTOGP);
    else secure.setInsecure();
    secure.setHandshakeTimeout(30);  // Sekunden; der TLS-Handshake braucht auf dem ESP32 etwas
  }
  HTTPClient http;
  http.useHTTP10(true);   // kein Chunked-Encoding -> direkt aus dem Stream parsen
  http.setTimeout(timeoutMs);
  http.setConnectTimeout(https ? 30000 : 8000);
  bool ok = false;
  if (!http.begin(https ? (WiFiClient &)secure : plain, url)) {
    err = "Verbindung fehlgeschlagen";
  } else {
    http.addHeader("Accept", "application/json");
    int code = http.GET();
    feedWdt();
    if (code != 200) {
      err = "HTTP " + String(code);
    } else if (!https) {
      DeserializationError e = deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter),
                                               DeserializationOption::NestingLimit(40));
      if (e) err = String("JSON: ") + e.c_str();
      else ok = true;
    } else {
      // HTTPS: Antwort erst komplett in den PSRAM laden. Direkt aus dem TLS-Stream zu parsen
      // bricht bei grossen Antworten ab, weil zwischen zwei TLS-Bloecken kurz "keine Daten" kommen.
      int len = http.getSize();   // -1 = unbekannt (bis Verbindungsende lesen)
      size_t cap = len > 0 ? (size_t)len + 1 : 64 * 1024;
      char *buf = (char *)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      size_t got = 0;
      if (buf) {
        WiFiClient *s = http.getStreamPtr();
        uint32_t lastData = millis();
        while (len < 0 || got < (size_t)len) {
          feedWdt();
          int avail = s->available();
          if (avail > 0) {
            if (got + avail + 1 > cap) {   // Puffer vergroessern
              size_t ncap = max(cap * 2, got + avail + 1);
              char *nb = (char *)heap_caps_realloc(buf, ncap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
              if (!nb) break;
              buf = nb;
              cap = ncap;
            }
            int n = s->read((uint8_t *)buf + got, min((size_t)avail, cap - got - 1));
            if (n > 0) { got += n; lastData = millis(); }
          } else if (!s->connected()) {
            break;
          } else if (millis() - lastData > timeoutMs) {
            break;
          } else {
            vTaskDelay(pdMS_TO_TICKS(5));
          }
        }
        if (len > 0 && got < (size_t)len) {
          err = "unvollstaendig (" + String(got) + "/" + String(len) + ")";
        } else {
          DeserializationError e = deserializeJson(doc, buf, got, DeserializationOption::Filter(filter),
                                                   DeserializationOption::NestingLimit(40));
          if (e) err = String("JSON: ") + e.c_str() + " (" + String(got) + " B)";
          else ok = true;
        }
        heap_caps_free(buf);
      } else {
        err = "kein Speicher";
      }
    }
    http.end();
  }
  xSemaphoreGive(netMtx);
  return ok;
}

time_t isoToUtc(const char *s) {
  int Y, M, D, h = 0, m = 0, sec = 0;
  if (!s || sscanf(s, "%d-%d-%d", &Y, &M, &D) != 3) return 0;
  const char *t = strchr(s, 'T');
  int offset = 0;
  if (t) {
    sscanf(t + 1, "%d:%d:%d", &h, &m, &sec);
    // Zeitzonen-Angabe hinter der Uhrzeit suchen
    const char *z = t + 1;
    while (*z && *z != 'Z' && *z != '+' && *z != '-') z++;
    if (*z == '+' || *z == '-') {
      int oh = 0, om = 0;
      sscanf(z + 1, "%d:%d", &oh, &om);
      offset = (oh * 3600 + om * 60) * (*z == '-' ? -1 : 1);
    }
  }
  int y = Y - (M <= 2);
  long era = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe = (unsigned)(y - era * 400);
  unsigned doy = (153 * (M + (M > 2 ? -3 : 9)) + 2) / 5 + D - 1;
  unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  long days = era * 146097 + (long)doe - 719468;
  return (time_t)days * 86400 + h * 3600 + m * 60 + sec - offset;
}
