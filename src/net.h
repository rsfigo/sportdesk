#pragma once
#include <Arduino.h>

#define HOSTNAME "sportdesk"          // erreichbar unter http://sportdesk.local
#define AP_NAME  "SportDesk-Setup"    // WLAN-Hotspot fuer die Ersteinrichtung

enum NetState { NET_CONNECTING, NET_PORTAL, NET_ONLINE, NET_OFFLINE };

void net_begin();
void net_loop();
NetState net_state();
bool time_valid();
String net_ip();
String net_ssid();
int net_rssi();
void net_reset_wifi();   // WLAN-Daten loeschen und neu starten
bool net_wifi_saved();   // es gibt gespeicherte WLAN-Daten (sonst: Ersteinrichtung)
String net_saved_ssid(); // Name des gespeicherten WLANs
