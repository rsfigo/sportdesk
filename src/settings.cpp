#include "settings.h"
#include <Preferences.h>
#include <time.h>
#include "display.h"

Settings cfg;
volatile bool g_settingsChanged = false;
volatile bool g_requestCalibration = false;

const TzOption TZ_OPTIONS[] = {
  {"Europe/Zurich", "CET-1CEST,M3.5.0,M10.5.0/3"},
  {"Europe/Berlin", "CET-1CEST,M3.5.0,M10.5.0/3"},
  {"Europe/Rome", "CET-1CEST,M3.5.0,M10.5.0/3"},
  {"Europe/Lisbon", "WET0WEST,M3.5.0/1,M10.5.0"},
  {"Europe/London", "GMT0BST,M3.5.0/1,M10.5.0"},
  {"Europe/Helsinki", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
  {"America/New_York", "EST5EDT,M3.2.0,M11.1.0"},
  {"UTC", "UTC0"},
};
const size_t TZ_OPTION_COUNT = sizeof(TZ_OPTIONS) / sizeof(TZ_OPTIONS[0]);

void settings_load() {
  Preferences p;
  p.begin("cfg", true);
  cfg.tzName = p.getString("tzName", cfg.tzName);
  cfg.tz = p.getString("tz", cfg.tz);
  cfg.brightness = p.getUChar("bri", cfg.brightness);
  cfg.nightEnabled = p.getBool("nightEn", cfg.nightEnabled);
  cfg.nightStart = p.getUChar("nightS", cfg.nightStart);
  cfg.nightEnd = p.getUChar("nightE", cfg.nightEnd);
  cfg.nightBrightness = p.getUChar("nightB", cfg.nightBrightness);
  cfg.mode = p.getUChar("mode", cfg.mode);
  cfg.saverMin = p.getUChar("saver", cfg.saverMin);
  p.end();
}

void settings_save() {
  Preferences p;
  p.begin("cfg", false);
  p.putString("tzName", cfg.tzName);
  p.putString("tz", cfg.tz);
  p.putUChar("bri", cfg.brightness);
  p.putBool("nightEn", cfg.nightEnabled);
  p.putUChar("nightS", cfg.nightStart);
  p.putUChar("nightE", cfg.nightEnd);
  p.putUChar("nightB", cfg.nightBrightness);
  p.putUChar("mode", cfg.mode);
  p.putUChar("saver", cfg.saverMin);
  p.end();
}

uint8_t settings_current_brightness() {
  if (cfg.nightEnabled) {
    time_t now = time(nullptr);
    if (now > 1700000000) {
      struct tm t;
      localtime_r(&now, &t);
      int h = t.tm_hour;
      bool night = cfg.nightStart <= cfg.nightEnd
                       ? (h >= cfg.nightStart && h < cfg.nightEnd)
                       : (h >= cfg.nightStart || h < cfg.nightEnd);
      if (night) return cfg.nightBrightness;
    }
  }
  return cfg.brightness;
}

void settings_apply() {
  setenv("TZ", cfg.tz.c_str(), 1);
  tzset();
  display_set_brightness(settings_current_brightness());
}
