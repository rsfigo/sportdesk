#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <time.h>

// JSON per HTTP(S) holen und direkt aus dem Stream parsen (mit Filter).
// Alle Abrufe laufen nacheinander (gemeinsamer Mutex), damit Fussball- und
// MotoGP-Task nicht gleichzeitig Speicher fuer TLS belegen.
bool httpGetJson(const String &url, JsonDocument &doc, JsonDocument &filter, String &err, uint32_t timeoutMs = 15000);

// JsonDocument-Speicher im PSRAM statt im knappen internen RAM:
//   JsonDocument doc(psramAllocator());
ArduinoJson::Allocator *psramAllocator();

// ISO-8601 ("2026-11-29T14:00:00+01:00", "2026-12-07T20:00Z") -> UTC-Zeitstempel
time_t isoToUtc(const char *s);
