// Widget-Katalog: einzige Quelle fuer Editor (ueber WebAssembly) und Display.
// Jedes Widget nennt Datentyp, Darstellungen, Datenquelle und die Optionen, die der Inspektor zeigt.
#include "lay_catalog.h"
#include <string.h>
#include <string>

// opts: box (Hintergrund, Rahmen, Rundung, Schatten, Innenabstand, Deckkraft), font (Hauptschrift),
//       font2 (Beschriftung), color, color2, accent, track, align, caption, text, shortcut, icon, count,
//       index, anim, number (Zahl-Animation), flex (Container)
static const char *BOX = "box,anim";
const LayDef LAY_DEFS[] = {
    // Zeit
    {"time.clock", "Zeit", "Uhr", "f017", "Aktuelle Uhrzeit des Displays", "time",
     "hm:Stunden:Minuten|hms:Mit Sekunden|hm_date:Mit Datum", "", "device", 200, 90, 60, 28,
     "font,font2,color,color2,align"},
    {"time.date", "Zeit", "Datum", "f073", "Heutiges Datum", "text", "long:Lang|short:Kurz|weekday:Wochentag", "",
     "device", 240, 40, 60, 20, "font,color,align"},
    // PC
    {"pc.cpu", "PC", "CPU-Last", "f2db", "Auslastung des Prozessors", "percent",
     "number:Zahl|bar:Balken|ring:Ring|graph:Verlauf", "pc.cpu", "pc", 140, 110, 50, 28,
     "font,font2,color,color2,accent,track,align,caption,number"},
    {"pc.cpu_temp", "PC", "CPU-Temperatur", "f2c9", "Temperatur des Prozessors (falls der PC sie meldet)", "number",
     "number:Zahl|ring:Ring", "pc.cpu_temp", "pc", 140, 110, 50, 28,
     "font,font2,color,color2,accent,track,align,caption"},
    {"pc.gpu", "PC", "GPU-Last", "f26c", "Auslastung der Grafikkarte (falls vorhanden)", "percent",
     "number:Zahl|bar:Balken|ring:Ring|graph:Verlauf", "pc.gpu", "pc", 140, 110, 50, 28,
     "font,font2,color,color2,accent,track,align,caption,number"},
    {"pc.gpu_temp", "PC", "GPU-Temperatur", "f2c9", "Temperatur der Grafikkarte (falls gemeldet)", "number",
     "number:Zahl|ring:Ring", "pc.gpu_temp", "pc", 140, 110, 50, 28,
     "font,font2,color,color2,accent,track,align,caption"},
    {"pc.ram", "PC", "Arbeitsspeicher", "f538", "Belegter Arbeitsspeicher", "percent",
     "number:Zahl|bar:Balken|ring:Ring|graph:Verlauf", "pc.ram", "pc", 140, 110, 50, 28,
     "font,font2,color,color2,accent,track,align,caption,number"},
    {"pc.vram", "PC", "Grafikspeicher", "f538", "Belegter Grafikspeicher (falls gemeldet)", "percent",
     "number:Zahl|bar:Balken|ring:Ring", "pc.vram", "pc", 140, 110, 50, 28,
     "font,font2,color,color2,accent,track,align,caption"},
    {"pc.disk", "PC", "Laufwerk", "f0a0", "Belegung eines Laufwerks", "percent", "number:Zahl|bar:Balken|ring:Ring",
     "pc.disk", "pc", 200, 60, 50, 28, "font,font2,color,color2,accent,track,align,caption,index"},
    {"pc.net_down", "PC", "Download", "f063", "Aktuelle Download-Rate", "rate", "number:Zahl|graph:Verlauf",
     "pc.net_down", "pc", 160, 90, 50, 28, "font,font2,color,color2,accent,align,caption"},
    {"pc.net_up", "PC", "Upload", "f062", "Aktuelle Upload-Rate", "rate", "number:Zahl|graph:Verlauf", "pc.net_up",
     "pc", 160, 90, 50, 28, "font,font2,color,color2,accent,align,caption"},
    {"pc.uptime", "PC", "Laufzeit", "f017", "Seit wann der PC läuft", "text", "text:Text", "pc.uptime", "pc", 180, 50,
     50, 20, "font,font2,color,color2,align,caption"},
    {"pc.window", "PC", "Aktives Fenster", "f2d0", "Titel des Fensters im Vordergrund", "text", "text:Text",
     "pc.window", "pc", 300, 50, 60, 20, "font,font2,color,color2,align,caption"},
    {"pc.online", "PC", "Internet", "f0ac", "Ist der PC online?", "bool", "dot:Punkt|text:Text", "pc.online", "pc",
     140, 36, 30, 20, "font,color,accent,align,caption"},
    // Musik
    {"media.now", "Musik", "Musik-Karte", "f001", "Cover, Titel, Interpret und Fortschritt", "media",
     "card:Karte|compact:Kompakt", "media.title", "pc", 300, 100, 140, 50, "font,font2,color,color2,accent,track"},
    {"media.cover", "Musik", "Cover", "f03e", "Albumcover des laufenden Titels", "image", "cover:Cover",
     "media.cover", "pc", 100, 100, 30, 30, ""},
    {"media.title", "Musik", "Titel & Interpret", "f001", "Was gerade läuft", "text",
     "title_artist:Titel + Interpret|title:Nur Titel", "media.title", "pc", 260, 56, 60, 20,
     "font,font2,color,color2,align"},
    {"media.controls", "Musik", "Steuerung", "f04b", "Zurück, Abspielen/Pause, Weiter", "controls",
     "buttons:Knöpfe", "media.playing", "pc", 200, 56, 120, 36, "font,color,accent"},
    {"media.progress", "Musik", "Fortschritt", "f04b", "Position im laufenden Titel", "percent", "bar:Balken",
     "media.progress", "pc", 260, 12, 40, 4, "accent,track"},
    // Claude
    {"claude.today", "Claude", "Tokens heute", "f544", "Heute verbrauchte Tokens (echte Werte)", "number",
     "number:Zahl|labeled:Zahl mit Titel", "claude.today", "pc", 240, 80, 80, 28,
     "font,font2,color,color2,align,caption,number"},
    {"claude.total", "Claude", "Tokens gesamt", "f544", "Alle Tokens seit Beginn der Protokolle", "number",
     "number:Zahl|labeled:Zahl mit Titel", "claude.total", "pc", 260, 80, 80, 28,
     "font,font2,color,color2,align,caption,number"},
    {"claude.h5", "Claude", "5-h-Limit", "f254", "Abo-Limit der letzten 5 Stunden (aus Claude Code)", "percent",
     "bar:Balken|ring:Ring|number:Zahl", "claude.h5", "pc", 220, 60, 60, 28,
     "font,font2,color,color2,accent,track,align,caption"},
    {"claude.d7", "Claude", "Wochenlimit", "f254", "Abo-Limit der Woche (aus Claude Code)", "percent",
     "bar:Balken|ring:Ring|number:Zahl", "claude.d7", "pc", 220, 60, 60, 28,
     "font,font2,color,color2,accent,track,align,caption"},
    {"claude.sessions", "Claude", "Aktive Sitzungen", "f0c0", "Wie viele Claude-Sitzungen gerade arbeiten", "number",
     "number:Zahl|labeled:Zahl mit Titel", "claude.sessions", "pc", 140, 80, 40, 28,
     "font,font2,color,color2,align,caption"},
    {"claude.state", "Claude", "Claude-Status", "f544", "Wichtigste Sitzung: arbeitet, wartet, fertig", "text",
     "text:Text|dot:Punkt + Text", "claude.state", "pc", 280, 50, 60, 20, "font,font2,color,color2,align"},
    // Fussball
    {"fb.match", "Fußball", "Spiel", "f1e3", "Live- oder angeheftetes Spiel, sonst das nächste deiner Teams",
     "match", "card:Karte|compact:Kompakt", "fb.match", "wifi", 300, 90, 140, 36,
     "font,font2,color,color2,accent,align"},
    {"fb.next", "Fußball", "Nächste Spiele", "f073", "Die nächsten Spiele deiner Ligen", "list", "list:Liste",
     "fb.next", "wifi", 300, 110, 120, 30, "font,color,color2,count"},
    // MotoGP
    {"gp.next", "MotoGP", "Nächster GP", "f21c", "Nächstes Rennwochenende mit Countdown", "gp",
     "card:Karte|countdown:Nur Countdown", "gp.next", "wifi", 260, 90, 100, 30,
     "font,font2,color,color2,accent,align"},
    // System
    {"sys.wifi", "System", "WLAN", "f1eb", "WLAN-Verbindung des Displays", "bool", "dot:Punkt|text:Text", "sys.wifi",
     "device", 160, 36, 30, 20, "font,color,accent,align"},
    {"sys.pc", "System", "PC-Verbindung", "f108", "Ist ein PC verbunden?", "bool", "dot:Punkt|text:Text", "sys.pc",
     "device", 200, 36, 30, 20, "font,color,accent,align"},
    // Shortcuts
    {"sc.button", "Shortcuts", "Shortcut-Knopf", "f11c", "Führt einen deiner Shortcuts auf dem PC aus", "button",
     "button:Knopf|icon:Nur Symbol", "sc", "pc", 112, 70, 50, 40, "font,color,shortcut"},
    // Gestaltung
    {"deco.text", "Gestaltung", "Text", "f031", "Eigener Text", "static", "text:Text", "", "device", 200, 40, 20, 14,
     "font,color,align,text"},
    {"deco.shape", "Gestaltung", "Fläche", "f0c8", "Rechteck oder Kreis als Hintergrund", "static",
     "rect:Rechteck|circle:Kreis", "", "device", 120, 80, 4, 4, ""},
    {"deco.line", "Gestaltung", "Linie", "f068", "Trennlinie", "static", "line:Linie", "", "device", 200, 2, 4, 1, ""},
    {"deco.icon", "Gestaltung", "Symbol", "f005", "Ein Symbol", "static", "icon:Symbol", "", "device", 48, 48, 14, 14,
     "font,color,align,icon"},
    // Container
    {"box.row", "Container", "Zeile", "f0db", "Ordnet enthaltene Widgets nebeneinander an", "container",
     "row:Nebeneinander", "", "device", 300, 90, 40, 20, "flex"},
    {"box.col", "Container", "Spalte", "f0c9", "Ordnet enthaltene Widgets untereinander an", "container",
     "col:Untereinander", "", "device", 160, 180, 40, 20, "flex"},
};
const int LAY_DEF_COUNT = sizeof(LAY_DEFS) / sizeof(LAY_DEFS[0]);

const LayDef *lay_def(const char *type) {
  for (int i = 0; i < LAY_DEF_COUNT; i++) if (!strcmp(LAY_DEFS[i].type, type)) return &LAY_DEFS[i];
  return nullptr;
}

static void jsonStr(std::string &o, const char *s) {
  o += '"';
  for (; *s; s++) {
    if (*s == '"' || *s == '\\') o += '\\';
    o += *s;
  }
  o += '"';
}

const char *lay_catalog_json() {
  static std::string out;
  if (!out.empty()) return out.c_str();
  out = "{\"schema\":1,\"screen\":{\"w\":480,\"h\":272,\"top\":36,\"nav\":40},\"widgets\":[";
  for (int i = 0; i < LAY_DEF_COUNT; i++) {
    const LayDef &d = LAY_DEFS[i];
    if (i) out += ',';
    out += "{\"type\":";
    jsonStr(out, d.type);
    out += ",\"cat\":";
    jsonStr(out, d.cat);
    out += ",\"name\":";
    jsonStr(out, d.name);
    out += ",\"icon\":";
    jsonStr(out, d.icon);
    out += ",\"desc\":";
    jsonStr(out, d.desc);
    out += ",\"dtype\":";
    jsonStr(out, d.dtype);
    out += ",\"views\":";
    jsonStr(out, d.views);
    out += ",\"key\":";
    jsonStr(out, d.key);
    out += ",\"src\":";
    jsonStr(out, d.src);
    out += ",\"w\":" + std::to_string(d.w) + ",\"h\":" + std::to_string(d.h) + ",\"minW\":" + std::to_string(d.minW) +
           ",\"minH\":" + std::to_string(d.minH) + ",\"opts\":";
    std::string opts = d.opts;
    if (strcmp(d.dtype, "container")) opts = std::string(BOX) + (opts.empty() ? "" : "," + opts);
    else opts = "box," + opts;
    jsonStr(out, opts.c_str());
    out += '}';
  }
  out += "]}";
  return out.c_str();
}
