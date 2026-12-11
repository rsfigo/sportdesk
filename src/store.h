#pragma once
// Dateien am Display (LittleFS-Partition "spiffs"): Layouts, Profile, Theme, Schriften.
// Uebertragung vom/zum PC in Stuecken mit Pruefsumme; eine Datei wird erst nach vollstaendigem,
// geprueftem Empfang ersetzt - ein Abbruch laesst den alten Stand intakt.
#include <Arduino.h>

void store_begin();                                   // Dateisystem einhaengen (bei Bedarf formatieren)
bool store_ok();
bool store_read(const char *path, String &out);       // Textdatei lesen
uint8_t *store_read_bin(const char *path, size_t &len);   // Binaerdatei in PSRAM (heap_caps_free!), nullptr = fehlt
bool store_write(const char *path, const String &data);   // atomar (tmp + rename)
bool store_exists(const char *path);
uint32_t store_version();                            // aendert sich bei jeder neuen/geloeschten Datei
void store_on_change(void (*fn)(const char *path));  // nach jeder empfangenen/geloeschten Datei
uint32_t store_crc32(const uint8_t *d, size_t n, uint32_t crc = 0);
