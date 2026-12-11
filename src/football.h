#pragma once
// Fussball-Daten: Spiele der gewaehlten Ligen von ESPN, angeheftete Spiele, Lieblingsteams

#include <Arduino.h>
#include <vector>

class WebServer;

struct League {
  const char *code;    // ESPN-Kuerzel
  const char *tag;     // Kurzname fuer die Anzeige
  const char *name;
};
extern const League LEAGUES[];
extern const uint8_t LEAGUE_COUNT;

enum MatchState : char { MS_PRE = 'p', MS_LIVE = 'i', MS_POST = 'o' };

// Ereignis: 'g' Tor, 'p' Elfmetertor, 'o' Eigentor, 'y' Gelb, 'r' Rot, 's' Wechsel, 'h' Halbzeit, 'f' Abpfiff
struct MatchEvent {
  String minute;       // "67'", "45'+2'"
  char kind;
  int8_t side;         // 1 Heim, 2 Gast, 0 keins
  String who, who2;    // Tor: Schuetze/Vorlage, Wechsel: rein/raus
  uint32_t sec;        // Spielsekunde (fuer eindeutige Schluessel)
};

struct Match {
  String id;
  uint8_t league;
  uint32_t fetchDay;     // JJJJMMTT der Abfrage, aus der das Spiel stammt
  time_t kickoff;        // UTC
  char state;            // MatchState
  String detail;         // z.B. "67'", "HT", "FT"
  String home, away;
  uint32_t homeId, awayId;
  int16_t homeScore, awayScore;   // -1 = noch kein Stand
  std::vector<MatchEvent> live;    // Tore/Karten aus dem Scoreboard, nur bei laufenden Spielen
};

struct MatchStat { const char *label; String home, away; float h, a; };
struct MatchDetail {
  String id;
  bool loaded = false;
  String error;
  std::vector<MatchStat> stats;
  std::vector<MatchEvent> events;   // neueste zuerst
  uint32_t version = 0;
};

void football_begin();                 // Pins/Favoriten laden, Hintergrund-Task starten
void football_loop();                  // im loop(): Aufraeumen der Pins nach Aktualisierung

uint32_t football_version();           // aendert sich bei jeder neuen Datenlage
void football_snapshot(std::vector<Match> &out, String &status);

bool football_is_pinned(const String &id);
void football_toggle_pin(const String &id);
bool football_is_favorite(uint32_t teamId);

// Match-Ansicht: Details (Statistik, Ereignisse) fuer ein Spiel laden lassen ("" = keins)
void football_detail_request(const String &id);
void football_detail_snapshot(MatchDetail &out);
uint32_t football_detail_version();

String football_web_section();         // HTML-Block fuer die Einstellungsseite
void football_web_routes(WebServer &server);

String status_text_de(const Match &m);  // "67'", "Pause", "Ende", "20:45" ...
