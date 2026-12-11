// SportDesk – MotoGP- und Fussball-Begleiter fuer das Guition JC4827W543R
// Display, Touch, LVGL, WLAN-Einrichtung, Uhrzeit, Einstellungen, Fussball- und MotoGP-Modus

#include <Arduino.h>
#include <lvgl.h>
#include "display.h"
#include "touch.h"
#include "settings.h"
#include "net.h"
#include "ui.h"
#include "football.h"
#include "motogp.h"
#include <esp_task_wdt.h>
#include <esp_system.h>
#include "pclink.h"

// Grund des letzten Neustarts (fuer Log und Webseite)
const char *reset_reason_de() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "Einschalten";
    case ESP_RST_SW: return "Neustart (Software)";
    case ESP_RST_PANIC: return "Absturz";
    case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: return "Watchdog (Haenger)";
    case ESP_RST_BROWNOUT: return "Unterspannung";
    case ESP_RST_USB: return "USB";
    case ESP_RST_EXT: return "Reset-Taste";
    default: return "unbekannt";
  }
}

// Watchdog: haengt loop() (UI) laenger als 30 s, startet das Geraet neu
static void watchdog_begin() {
  esp_task_wdt_config_t c = {.timeout_ms = 30000, .idle_core_mask = 0, .trigger_panic = true};
  if (esp_task_wdt_reconfigure(&c) != ESP_OK) esp_task_wdt_init(&c);
  esp_task_wdt_add(NULL);
}

// Notbremse: wird der interne Speicher (WLAN/TLS) dauerhaft knapp, lieber sauber neu starten
static void heap_guard() {
  static uint8_t lowCount = 0;
  size_t block = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (block < 12 * 1024) {
    if (++lowCount >= 12) {   // 12 x 5 s = 1 Minute am Stueck
      Serial.printf("Interner Speicher knapp (%u B Block) - Neustart\n", (unsigned)block);
      delay(200);
      ESP.restart();
    }
  } else {
    lowCount = 0;
  }
}

void setup() {
  Serial.setRxBufferSize(32768);   // Bilder vom PC kommen in grossen Bloecken
  Serial.begin(115200);
  delay(200);
  pclink_begin();
  Serial.printf("\n=== SportDesk startet (letzter Neustart: %s) ===\n", reset_reason_de());
  watchdog_begin();

  settings_load();
  bool ok = display_init();
  if (!ok) Serial.println("FEHLER: Display-Init fehlgeschlagen");
  display_set_brightness(cfg.brightness);

  touch_init();
  if (!touch_calibrated()) touch_calibrate();

  lvgl_init();
  ui_init();
  settings_apply();
  net_begin();
  football_begin();
  motogp_begin();
  Serial.println("Bereit.");
}

void loop() {
  static uint32_t lastUi = 0, lastBri = 0, lastStatus = 0;
  uint32_t now = millis();

  if (esp_task_wdt_status(NULL) == ESP_OK) esp_task_wdt_reset();
  lv_timer_handler();
  net_loop();
  football_loop();
  pclink_loop();

  if (g_requestCalibration) {
    g_requestCalibration = false;
    touch_calibrate();
    lv_obj_invalidate(lv_screen_active());
  }
  if (g_settingsChanged) {
    g_settingsChanged = false;
    settings_apply();
  }
  if (now - lastUi > 250) {
    lastUi = now;
    ui_update();
  }
  if (now - lastBri > 30000) {   // Nachtmodus pruefen
    lastBri = now;
    display_set_brightness(settings_current_brightness());
  }
  if (now - lastStatus > 5000) {
    lastStatus = now;
    heap_guard();
    const char *st[] = {"verbinde", "Hotspot", "online", "offline"};
    time_t t = time(nullptr);
    struct tm tm;
    localtime_r(&t, &tm);
    Serial.printf("Status: WLAN=%s IP=%s Zeit=%02d:%02d:%02d %s | Heap %u KB, PSRAM %u KB\n",
                  st[net_state()], net_ip().c_str(), tm.tm_hour, tm.tm_min, tm.tm_sec,
                  time_valid() ? "(ok)" : "(ungueltig)", ESP.getFreeHeap() / 1024, ESP.getFreePsram() / 1024);
    Serial.printf("        Laufzeit %lu min, groesster Block %u KB\n", millis() / 60000,
                  (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024));
  }
  delay(5);
}
