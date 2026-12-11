#pragma once
// Claude-Code-Genehmigungen auf dem Display (Nachrichten "perm"/"perm_end" vom PC, Antwort "perm_ans").
void perm_begin();   // Empfaenger registrieren (nach ui_init)
void perm_loop();
bool perm_showing();   // Genehmigungsdialog gerade offen    // im ui_update() aufrufen
