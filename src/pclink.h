#pragma once
// Verbindung zum PC-Begleitprogramm (tools/pclink) ueber USB-Seriell.
// Zeilen "#J{json}" in beide Richtungen, alle anderen Zeilen sind Log bzw. Diagnosebefehle.
// Laeuft komplett im loop()-Thread (wie LVGL), daher ohne Mutex.

#include <Arduino.h>
#include <lvgl.h>
#include <ArduinoJson.h>
#include <vector>

struct PcMedia {
  bool active = false;      // es gibt eine Wiedergabe-Session
  bool playing = false;
  String title, artist, album, app;
  uint32_t posMs = 0, durMs = 0;
  uint32_t posAt = 0;       // millis() beim Empfang von posMs
  uint32_t coverId = 0;     // 0 = kein Cover
  uint32_t posNow() const;  // aktuelle Position (beim Abspielen hochgerechnet)
};

struct PcDisk { String name; float usedGb, totalGb; };

struct PcSys {
  bool valid = false;
  float cpu = -1, cpuTemp = -1;          // %, °C (-1 = nicht verfuegbar)
  float gpu = -1, gpuTemp = -1;
  float vramUsed = -1, vramTotal = -1;   // MB
  float ramUsed = 0, ramTotal = 0;       // GB
  float down = 0, up = 0;                // Bytes/s
  std::vector<PcDisk> disks;
  String window, process, gpuName, cpuName;
  uint32_t uptimeS = 0;
  int8_t internet = -1;                  // 1 ja, 0 nein, -1 unbekannt
  uint32_t at = 0;                       // millis() des Empfangs
  float netHist[30] = {0};               // Download-Verlauf (Bytes/s), aeltester zuerst
  float netHistUp[30] = {0};
};

void pclink_begin();
void pclink_loop();               // im loop() aufrufen
bool pclink_connected();          // Herzschlag in den letzten 6 s
String pclink_pc_name();
String pclink_pc_os();            // "mac" | "windows" | "" (unbekannt)          // Name des verbundenen PCs ("" = unbekannt)
uint32_t pclink_version();        // aendert sich bei neuen Daten
const PcMedia &pclink_media();
const PcSys &pclink_sys();
const lv_image_dsc_t *pclink_image(uint32_t id);   // Bild vom PC (Cover, Profilbild), nullptr = (noch) nicht da
void pclink_send_cmd(const char *action);   // "prev", "pp", "next"
void pclink_send_json(const String &json);  // beliebige Nachricht an den PC

// Weitere Empfaenger (Discord, Claude ...) registrieren sich fuer ihren Nachrichtentyp "t"
typedef void (*PcHandler)(JsonObjectConst msg);
void pclink_on(const char *type, PcHandler h);
