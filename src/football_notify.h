#pragma once
// Benachrichtigungen fuer angeheftete Spiele (Stern): Anpfiff, Tor, Gelb, Rot, Halbzeit, Ende.
// Jedes Ereignis genau einmal; nach einem Neustart wird Bekanntes nicht erneut gemeldet.
void fbnotify_loop();        // im ui_update() aufrufen (LVGL-Thread)
void fbnotify_demo_start();  // Test ohne WLAN: simuliertes Spiel durch dieselbe Logik (Diagnosebefehl "fbdemo")
