#pragma once
#include <Arduino.h>
#include <vector>

// MotoGP-Daten von api.motogp.pulselive.com (Kalender, Ergebnisse, WM-Stand)

struct GpSession {
  String code;          // FP1, PR, FP2, Q1, Q2, SPR, WUP, RAC
  time_t start, end;
};

struct GpEvent {
  String shortName;     // "THA"
  String title;         // "GP Thailand"
  String circuit;       // "Chang International Circuit"
  time_t start, end;
  bool finished;
  uint8_t round;
  int season;
  std::vector<GpSession> sessions;   // nur MotoGP-Klasse, leer solange der Zeitplan fehlt
};

struct GpRow {
  int16_t pos;          // -1 = nicht gewertet
  uint16_t number;
  String rider, team, value;   // value: Zeit/Abstand, Rundenzeit oder Punkte-Rueckstand
  int16_t points;       // -1 = keine Punkte anzeigen
};

// Live-Timing waehrend einer Session (v1/timing-gateway/livetiming-lite)
struct GpLiveRow {
  int16_t pos;          // 0 = noch keine Zeit
  uint16_t number;
  String rider, bike, value;   // value: Rundenzeit (P1), Abstand oder "Runde x/y"
  bool pit;
  uint32_t color;       // Teamfarbe (RGB)
};

struct GpLive {
  bool active = false;      // Live-Ansicht zeigen
  bool finished = false;    // Session laut Zeitnahme beendet
  bool test = false;        // per /livetest erzwungen
  String title, session;    // "GP Thailand", "Rennen"
  int lap = 0, laps = 0;    // Runde des Fuehrenden / Gesamtrunden (nur Rennen)
  time_t sessEnd = 0;       // geplantes Ende laut Zeitplan (0 = unbekannt)
  time_t updated = 0;
  std::vector<GpLiveRow> rows;
};

enum GpTable : uint8_t { GT_RACE, GT_SPRINT, GT_QUALI, GT_STAND, GT_COUNT };

struct GpData {
  std::vector<GpEvent> calendar;     // GPs der aktuellen (und ggf. naechsten) Saison
  String resultTitle;                // "GP Valencia 2026"
  int standYear = 0;
  std::vector<GpRow> tables[GT_COUNT];
  String status;                     // "Aktualisiert 14:05" / Fehler
  GpLive live;
};

void motogp_begin();
uint32_t motogp_version();
// Tab zeigen? Ja von 7 Tagen vor bis 2 Tage nach einem GP-Wochenende und waehrend Live-Timing.
// In der Winterpause (oder ohne Kalenderdaten) nein.
bool motogp_relevant();
void motogp_snapshot(GpData &out);
void motogp_live_test(uint32_t seconds);         // Live-Ansicht mit den Daten der letzten Session testen
String gp_session_name_de(const String &code);   // "RAC" -> "Rennen"
