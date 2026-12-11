"""Ablage fuer den SportDesk-Editor: Layouts, Themes, Profile, Farbpaletten.

Ordner: ~/.sportdesk/editor/  (layouts/, themes/, backup/, profiles.json, palettes.json, sync.json)
- Jede Datei hat "schema" (Format-Version) und "rev" (steigt bei jedem Speichern) -> Migration + Konflikterkennung.
- Vor jedem Ueberschreiben/Loeschen eine Kopie in backup/ (je Objekt die letzten 20).
- Defekte Datei -> umbenannt in .defekt, die letzte gute Sicherung wird geladen.
- Alles, was gespeichert oder importiert wird, wird vollstaendig geprueft (feste Schluessel, Typen, Grenzen).
  Das Display bekommt nur geprueftes JSON - nie Code.
"""
import copy
import glob
import json
import logging
import os
import re
import secrets
import time

log = logging.getLogger("editor")

SCHEMA = 1
BASE = os.path.join(os.path.expanduser("~"), ".sportdesk", "editor")
HERE = os.path.dirname(os.path.abspath(__file__))
FONT_DIRS = [os.path.join(HERE, "..", "editor", "fonts"), os.path.join(HERE, "editor", "fonts")]
BACKUP_KEEP = 20
MAX_WIDGETS = 60
MAX_LAYOUT_BYTES = 48 * 1024

SCREEN_W, SCREEN_H, TOP_H, NAV_H = 480, 272, 36, 40
TOKENS = ["bg", "panel", "panel2", "panel3", "text", "dim", "accent", "live", "warn", "err", "pin", "fb", "gp", "pc",
          "claude", "discord", "keys"]
TABS = ["home", "football", "motogp", "pc", "claude", "keys"]
ANIM_ENTER = ["none", "fade", "slide_up", "slide_down", "slide_left", "slide_right", "scale", "bounce", "flip"]
ANIM_EXIT = ["none", "fade", "slide_down", "scale"]
ANIM_LOOP = ["none", "pulse", "blink", "float"]
ANIM_EASE = ["linear", "in", "out", "inout", "overshoot", "bounce"]
ANIM_NUMBER = ["none", "smooth"]
ANIM_CHANGE = ["none", "flash", "pulse"]

RE_COLOR = re.compile(r"^(#[0-9a-fA-F]{6}|#[0-9a-fA-F]{3}|@[a-z0-9]{2,8})$")
RE_LAYOUT_ID = re.compile(r"^L_[a-z0-9]{6,16}$")
RE_THEME_ID = re.compile(r"^T_[a-z0-9]{3,16}$")
RE_WIDGET_ID = re.compile(r"^w[a-z0-9]{1,12}$")
RE_TYPE = re.compile(r"^[a-z]{2,8}\.[a-z0-9_]{2,16}$")
RE_VIEW = re.compile(r"^[a-z_]{2,16}$")
RE_ICON = re.compile(r"^f[0-9a-f]{3}$")
RE_SC_ID = re.compile(r"^[A-Za-z0-9_-]{1,40}$")
RE_PROFILE_KEY = re.compile(r"^(standalone|pc|os:(mac|win)|pc:.{1,24})$")


class EditorError(ValueError):
    """Ungueltige Daten - Meldung ist fuer den Benutzer gedacht (deutsch)."""


# ---------------------------------------------------------------- Schriften
def font_dir():
    for d in FONT_DIRS:
        if os.path.isdir(d):
            return os.path.abspath(d)
    return None


def font_families():
    """{"Inter": ["Regular","Medium","Bold"], ...} aus den mitgelieferten TTF-Dateien."""
    fam = {}
    d = font_dir()
    for p in sorted(glob.glob(os.path.join(d, "*.ttf"))) if d else []:
        name = os.path.basename(p)[:-4]
        if name == "FontAwesome" or "-" not in name:
            continue
        f, w = name.rsplit("-", 1)
        fam.setdefault(f, []).append(w)
    return fam


def font_path(name):
    d = font_dir()
    if not d or not re.match(r"^[A-Za-z0-9]+(-[A-Za-z]+)?$", name):
        return None
    p = os.path.join(d, name + ".ttf")
    return p if os.path.exists(p) else None


# ---------------------------------------------------------------- Pruefung
def _int(v, lo, hi, name, default=None):
    if v is None:
        if default is None:
            raise EditorError(f"{name} fehlt")
        return default
    if isinstance(v, bool) or not isinstance(v, (int, float)):
        raise EditorError(f"{name}: keine Zahl")
    v = int(round(v))
    if v < lo or v > hi:
        raise EditorError(f"{name} muss zwischen {lo} und {hi} liegen")
    return v


def _str(v, maxlen, name, default=""):
    if v is None:
        return default
    if not isinstance(v, str):
        raise EditorError(f"{name}: kein Text")
    v = v.replace("\r", "").replace("\x00", "")
    if len(v) > maxlen:
        raise EditorError(f"{name} ist zu lang (höchstens {maxlen} Zeichen)")
    return v


def _color(v, name):
    if v in (None, ""):
        return None
    if not isinstance(v, str) or not RE_COLOR.match(v):
        raise EditorError(f"{name}: ungültige Farbe {v!r}")
    if v.startswith("@") and v[1:] not in TOKENS:
        raise EditorError(f"{name}: unbekannte Theme-Farbe {v}")
    return v


def _choice(v, allowed, name, default):
    if v is None:
        return default
    if v not in allowed:
        raise EditorError(f"{name}: {v!r} ist nicht erlaubt")
    return v


STYLE_INT = {"bgOpa": (0, 100), "radius": (0, 200), "bw": (0, 12), "bcOpa": (0, 100), "shadow": (0, 30),
             "sox": (-20, 20), "soy": (-20, 20), "sOpa": (0, 100), "pad": (0, 40), "opa": (0, 100),
             "size": (0, 160), "size2": (0, 80), "ls": (-5, 30), "lh": (-10, 40)}
STYLE_COLOR = ["bg", "bg2", "bc", "sc", "color", "color2", "accent", "track", "tsColor"]
WEIGHTS = ["Regular", "Medium", "Bold"]


def _style(s):
    if s is None:
        return {}
    if not isinstance(s, dict):
        raise EditorError("Stil ungültig")
    out = {}
    fams = font_families()
    for k, v in s.items():
        if k in STYLE_INT:
            lo, hi = STYLE_INT[k]
            out[k] = _int(v, lo, hi, f"Stil {k}")
        elif k in STYLE_COLOR:
            c = _color(v, f"Farbe {k}")
            if c:
                out[k] = c
        elif k == "font":
            v = _str(v, 24, "Schrift")
            if v and v != "System" and v not in fams:
                raise EditorError(f"Schrift {v} ist nicht verfügbar")
            if v:
                out[k] = v
        elif k in ("weight", "weight2"):
            out[k] = _choice(v, WEIGHTS, "Schriftstärke", "Bold")
        elif k == "align":
            out[k] = _choice(v, ["left", "center", "right"], "Ausrichtung", "center")
        elif k == "grad":
            out[k] = _choice(v, ["ver", "hor"], "Verlauf", "ver")
        elif k == "case":
            out[k] = _choice(v, ["none", "upper", "lower"], "Schreibweise", "none")
        elif k == "tshadow":
            out[k] = bool(v)
        else:
            raise EditorError(f"Unbekannte Stil-Option {k}")
    return out


def _anim(a):
    if a is None:
        return {}
    if not isinstance(a, dict):
        raise EditorError("Animation ungültig")
    out = {}
    lists = {"enter": ANIM_ENTER, "exit": ANIM_EXIT, "loop": ANIM_LOOP, "ease": ANIM_EASE, "number": ANIM_NUMBER,
             "change": ANIM_CHANGE}
    nums = {"ms": (0, 5000), "delay": (0, 10000), "loopMs": (200, 10000), "numMs": (0, 5000), "intensity": (10, 200)}
    for k, v in a.items():
        if k in lists:
            out[k] = _choice(v, lists[k], f"Animation {k}", lists[k][0])
        elif k in nums:
            out[k] = _int(v, *nums[k], f"Animation {k}")
        else:
            raise EditorError(f"Unbekannte Animations-Option {k}")
    return out


def _opt(o):
    if o is None:
        return {}
    if not isinstance(o, dict):
        raise EditorError("Optionen ungültig")
    out = {}
    for k, v in o.items():
        if k in ("caption",):
            out[k] = _str(v, 40, "Titel")
        elif k == "text":
            out[k] = _str(v, 200, "Text")
        elif k == "icon":
            v = _str(v, 5, "Symbol")
            if v and not RE_ICON.match(v):
                raise EditorError("Symbol ungültig")
            out[k] = v
        elif k == "shortcut":
            v = _str(v, 40, "Shortcut")
            if v and not RE_SC_ID.match(v):
                raise EditorError("Shortcut ungültig")
            out[k] = v
        elif k == "index":
            out[k] = _int(v, 0, 3, "Laufwerk")
        elif k == "count":
            out[k] = _int(v, 1, 8, "Anzahl")
        elif k == "gap":
            out[k] = _int(v, 0, 40, "Abstand")
        elif k == "justify":
            out[k] = _choice(v, ["start", "center", "end", "between", "evenly"], "Verteilung", "start")
        elif k == "cross":
            out[k] = _choice(v, ["start", "center", "end"], "Ausrichtung quer", "center")
        elif k == "grow":
            out[k] = bool(v)
        else:
            raise EditorError(f"Unbekannte Option {k}")
    return out


def validate_layout(d):
    if not isinstance(d, dict):
        raise EditorError("Layout ungültig")
    d = migrate_layout(copy.deepcopy(d))
    lid = d.get("id")
    if not isinstance(lid, str) or not RE_LAYOUT_ID.match(lid):
        raise EditorError("Layout-ID ungültig")
    out = {
        "schema": SCHEMA, "id": lid,
        "name": _str(d.get("name"), 40, "Name") or "Ohne Namen",
        "rev": _int(d.get("rev"), 0, 10 ** 9, "Version", 0),
        "updated": _int(d.get("updated"), 0, 4 * 10 ** 9, "Zeit", int(time.time())),
        "by": _str(d.get("by"), 40, "PC"),
        "area": _choice(d.get("area"), ["content", "full"], "Fläche", "content"),
        "theme": d.get("theme") if isinstance(d.get("theme"), str) and RE_THEME_ID.match(d.get("theme") or "") else "T_nacht",
        "grid": _int(d.get("grid"), 1, 64, "Raster", 8),
        "snap": bool(d.get("snap", True)),
    }
    bg = d.get("bg") or {}
    if not isinstance(bg, dict):
        raise EditorError("Hintergrund ungültig")
    out["bg"] = {k: v for k, v in {"color": _color(bg.get("color"), "Hintergrund"), "color2": _color(bg.get("color2"), "Verlauf"),
                                     "dir": _choice(bg.get("dir"), ["ver", "hor"], "Verlauf", "ver")}.items() if v}
    ws = d.get("widgets")
    if not isinstance(ws, list):
        raise EditorError("Widgets fehlen")
    if len(ws) > MAX_WIDGETS:
        raise EditorError(f"Höchstens {MAX_WIDGETS} Widgets pro Seite")
    aw, ah = (SCREEN_W, SCREEN_H) if out["area"] == "full" else (SCREEN_W, SCREEN_H - TOP_H - NAV_H)
    ids, outw = set(), []
    for i, w in enumerate(ws):
        if not isinstance(w, dict):
            raise EditorError(f"Widget {i + 1} ungültig")
        wid = w.get("id")
        if not isinstance(wid, str) or not RE_WIDGET_ID.match(wid) or wid in ids:
            raise EditorError(f"Widget {i + 1}: ID ungültig oder doppelt")
        ids.add(wid)
        t = w.get("type")
        if not isinstance(t, str) or not RE_TYPE.match(t):
            raise EditorError(f"Widget {wid}: Typ ungültig")
        x = _int(w.get("x"), -SCREEN_W, 2 * SCREEN_W, "X")
        y = _int(w.get("y"), -SCREEN_H, 2 * SCREEN_H, "Y")
        ww = _int(w.get("w"), 1, 2 * SCREEN_W, "Breite")
        hh = _int(w.get("h"), 1, 2 * SCREEN_H, "Höhe")
        inside = _str(w.get("in"), 13, "Container")
        if not inside and (x + ww <= 0 or y + hh <= 0 or x >= aw or y >= ah):
            raise EditorError(f"Widget {wid} liegt komplett außerhalb des Bildschirms")
        ow = {"id": wid, "type": t, "x": x, "y": y, "w": ww, "h": hh, "z": _int(w.get("z"), -1000, 1000, "Ebene", 0)}
        v = w.get("view")
        if v is not None:
            if not isinstance(v, str) or not RE_VIEW.match(v):
                raise EditorError(f"Widget {wid}: Darstellung ungültig")
            ow["view"] = v
        if inside:
            ow["in"] = inside
        for k in ("hidden", "locked"):
            if w.get(k):
                ow[k] = True
        n = _str(w.get("name"), 40, "Widget-Name")
        if n:
            ow["name"] = n
        st, an, op = _style(w.get("style")), _anim(w.get("anim")), _opt(w.get("opt"))
        if st:
            ow["style"] = st
        if an:
            ow["anim"] = an
        if op:
            ow["opt"] = op
        outw.append(ow)
    for w in outw:   # Container muessen existieren und Container-Typ haben
        if w.get("in"):
            c = next((x for x in outw if x["id"] == w["in"]), None)
            if not c or not c["type"].startswith("box."):
                raise EditorError(f"Widget {w['id']}: Container fehlt")
    out["widgets"] = outw
    if len(json.dumps(out)) > MAX_LAYOUT_BYTES:
        raise EditorError("Layout ist zu groß")
    return out


def validate_theme(d):
    if not isinstance(d, dict):
        raise EditorError("Theme ungültig")
    tid = d.get("id")
    if not isinstance(tid, str) or not RE_THEME_ID.match(tid):
        raise EditorError("Theme-ID ungültig")
    cols = d.get("colors") or {}
    if not isinstance(cols, dict):
        raise EditorError("Theme-Farben ungültig")
    oc = {}
    for k, v in cols.items():
        if k not in TOKENS:
            raise EditorError(f"Unbekannte Theme-Farbe {k}")
        if not isinstance(v, str) or not re.match(r"^#[0-9a-fA-F]{6}$", v):
            raise EditorError(f"Theme-Farbe {k} ungültig")
        oc[k] = v.upper()
    font = _str(d.get("font"), 24, "Schrift") or "Montserrat"
    if font != "System" and font not in font_families():
        raise EditorError(f"Schrift {font} ist nicht verfügbar")
    return {"schema": SCHEMA, "id": tid, "name": _str(d.get("name"), 30, "Name") or "Theme",
            "rev": _int(d.get("rev"), 0, 10 ** 9, "Version", 0), "updated": _int(d.get("updated"), 0, 4 * 10 ** 9, "Zeit", 0),
            "colors": oc, "radius": _int(d.get("radius"), 0, 60, "Rundung", 12), "font": font,
            "reduceMotion": bool(d.get("reduceMotion", False))}


def validate_profiles(d):
    if not isinstance(d, dict):
        raise EditorError("Profile ungültig")
    m = d.get("map") or {}
    tabs = d.get("tabs") or {}
    if not isinstance(m, dict) or not isinstance(tabs, dict):
        raise EditorError("Profile ungültig")
    om, ot = {}, {}
    for k, e in m.items():
        if not RE_PROFILE_KEY.match(k):
            raise EditorError(f"Profil {k} ungültig")
        if isinstance(e, str):
            e = {"id": e}
        if not isinstance(e, dict):
            raise EditorError(f"Profil {k} ungültig")
        lid = e.get("id") or ""
        if lid and not RE_LAYOUT_ID.match(lid):
            raise EditorError(f"Profil {k}: Layout ungültig")
        om[k] = {"id": lid, "at": _int(e.get("at"), 0, 4 * 10 ** 9, "Zeit", 0), "by": _str(e.get("by"), 40, "PC")}
    for k, t in tabs.items():
        if not RE_PROFILE_KEY.match(k) or not isinstance(t, list) or len(t) > len(TABS):
            raise EditorError(f"Tabs für {k} ungültig")
        if any(x not in TABS for x in t) or len(set(t)) != len(t):
            raise EditorError(f"Tabs für {k} ungültig")
        ot[k] = list(t)
    return {"schema": SCHEMA, "rev": _int(d.get("rev"), 0, 10 ** 9, "Version", 0), "map": om, "tabs": ot,
            "tabsAt": {k: _int(v, 0, 4 * 10 ** 9, "Zeit", 0) for k, v in (d.get("tabsAt") or {}).items()
                       if RE_PROFILE_KEY.match(k)}}


# ---------------------------------------------------------------- Migration
def migrate_layout(d):
    """Aeltere Formate auf das aktuelle bringen. Version 0 (ohne "schema") = Entwurf ohne Raster-Angaben."""
    s = d.get("schema", 0)
    if s == 0:
        d.setdefault("grid", 8)
        d.setdefault("area", "content")
        d["schema"] = 1
    if d.get("schema") != SCHEMA:
        raise EditorError(f"Layout-Format {d.get('schema')} ist neuer als dieser Editor - bitte pclink aktualisieren")
    return d


# ---------------------------------------------------------------- Vorlagen
def _wid():
    return "w" + secrets.token_hex(3)


def new_layout_id():
    return "L_" + secrets.token_hex(5)


def default_themes():
    t = lambda tid, name, cols, radius=12, font="Montserrat": {"schema": SCHEMA, "id": tid, "name": name, "rev": 1,
                                                               "updated": 0, "colors": cols, "radius": radius,
                                                               "font": font, "reduceMotion": False}
    nacht = {"bg": "#0F121C", "panel": "#1E2436", "panel2": "#2A3148", "panel3": "#343D5A", "text": "#F0F0F5",
             "dim": "#8C96AA", "accent": "#3A8DFF", "live": "#4BE08A", "warn": "#E0A030", "err": "#E04050",
             "pin": "#FFD23C", "fb": "#2ECC71", "gp": "#E10600", "pc": "#3A8DFF", "claude": "#D97757",
             "discord": "#5865F2", "keys": "#9B6BFF"}
    return [
        t("T_nacht", "Nacht", nacht),
        t("T_graphit", "Graphit", {**nacht, "bg": "#101010", "panel": "#1C1C1E", "panel2": "#2C2C2E", "panel3": "#3A3A3C",
                                   "dim": "#98989F", "accent": "#0A84FF"}, 16, "Inter"),
        t("T_ozean", "Ozean", {**nacht, "bg": "#06141F", "panel": "#0D2433", "panel2": "#133447", "panel3": "#1B4460",
                               "accent": "#2EC4E6", "dim": "#86A6B8"}, 14, "Poppins"),
        t("T_glut", "Glut", {**nacht, "bg": "#160D0A", "panel": "#26150F", "panel2": "#3A2017", "panel3": "#4D2B1F",
                             "accent": "#FF7A3D", "dim": "#B39385", "text": "#FFF3EC"}, 10, "Oswald"),
        t("T_hell", "Hell", {**nacht, "bg": "#F2F2F7", "panel": "#FFFFFF", "panel2": "#E5E5EA", "panel3": "#D1D1D6",
                             "text": "#1C1C1E", "dim": "#6C6C70", "accent": "#007AFF"}, 14, "Inter"),
    ]


def template_layouts(by):
    """Startvorlagen - nur echte Widgets (zeigen ohne Datenquelle ehrlich "–")."""
    now = int(time.time())

    def L(name, theme, widgets, area="content", bg=None):
        return {"schema": SCHEMA, "id": new_layout_id(), "name": name, "rev": 1, "updated": now, "by": by, "area": area,
                "theme": theme, "grid": 8, "snap": True, "bg": bg or {}, "widgets": widgets}

    def W(t, x, y, w, h, view=None, style=None, opt=None, anim=None, z=0):
        d = {"id": _wid(), "type": t, "x": x, "y": y, "w": w, "h": h, "z": z}
        if view:
            d["view"] = view
        if style:
            d["style"] = style
        if opt:
            d["opt"] = opt
        if anim:
            d["anim"] = anim
        return d
    fade = {"enter": "fade", "ms": 500}
    return [
        L("Minimal", "T_graphit", [
            W("time.clock", 16, 18, 300, 110, "hm", {"size": 84, "align": "left", "weight": "Bold"}, anim=fade),
            W("time.date", 20, 126, 300, 34, "long", {"size": 20, "align": "left", "color": "@dim", "weight": "Medium"},
              anim={**fade, "delay": 120}),
            W("claude.today", 296, 40, 176, 110, "labeled", {"size": 22, "bg": "@panel", "radius": 16},
              {"caption": "Tokens heute"}, {**fade, "delay": 200, "number": "smooth"}),
        ]),
        L("PC-Monitor", "T_nacht", [
            W("pc.cpu", 8, 8, 112, 112, "ring", {"accent": "@pc"}, {"caption": "CPU"}, {"enter": "scale", "ms": 450}),
            W("pc.ram", 128, 8, 112, 112, "ring", {"accent": "@live"}, {"caption": "RAM"}, {"enter": "scale", "ms": 450, "delay": 80}),
            W("pc.gpu", 248, 8, 112, 112, "ring", {"accent": "@claude"}, {"caption": "GPU"}, {"enter": "scale", "ms": 450, "delay": 160}),
            W("pc.cpu_temp", 368, 8, 104, 112, "number", {"size": 26}, {"caption": "CPU °C"}, {"enter": "scale", "ms": 450, "delay": 240}),
            W("pc.net_down", 8, 128, 228, 60, "graph", {"accent": "@pc"}, {"caption": "Download"}),
            W("pc.net_up", 244, 128, 228, 60, "graph", {"accent": "@live"}, {"caption": "Upload"}),
        ]),
        L("Musik", "T_ozean", [
            W("media.now", 8, 8, 464, 120, "card", {"size": 22}, anim={"enter": "slide_up", "ms": 450}),
            W("media.controls", 120, 136, 240, 52, "buttons", {"bgOpa": 0}),
        ]),
        L("Claude", "T_glut", [
            W("claude.today", 8, 8, 280, 96, "labeled", {"size": 34, "align": "left"}, {"caption": "Tokens heute"},
              {"enter": "fade", "number": "smooth", "change": "flash"}),
            W("claude.sessions", 296, 8, 176, 96, "labeled", {"size": 34}, {"caption": "Aktive Sitzungen"}),
            W("claude.h5", 8, 112, 228, 76, "bar", {"size": 18}, {"caption": "5-h-Limit"}),
            W("claude.d7", 244, 112, 228, 76, "bar", {"size": 18}, {"caption": "Woche"}),
        ]),
        L("Fußball", "T_nacht", [
            W("fb.match", 8, 8, 464, 92, "card", {"accent": "@live"}, anim={"enter": "slide_down", "ms": 400}),
            W("fb.next", 8, 108, 300, 80, "list", {"size": 14}, {"count": 4}),
            W("time.clock", 316, 108, 156, 80, "hm", {"size": 40, "bg": "@panel", "bgOpa": 100, "radius": 12}),
        ]),
    ]


# ---------------------------------------------------------------- Ablage
def _atomic_write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False, indent=1)
    os.replace(tmp, path)


class EditorStore:
    def __init__(self, pc_name, base=BASE):
        self.base = base
        self.pc = pc_name
        self.version = 1             # steigt bei jeder Aenderung (fuer den Abgleich mit dem Display)
        self.notices = []            # Hinweise fuer den Editor (Konflikte, wiederhergestellte Dateien)
        for d in ("layouts", "themes", "backup"):
            os.makedirs(os.path.join(base, d), exist_ok=True)
        if not glob.glob(os.path.join(base, "themes", "*.json")):
            for t in default_themes():
                _atomic_write(self._path("themes", t["id"]), t)
        if not glob.glob(os.path.join(base, "layouts", "*.json")) and not os.path.exists(os.path.join(base, ".vorlagen")):
            for l in template_layouts(pc_name):
                _atomic_write(self._path("layouts", l["id"]), l)
            open(os.path.join(base, ".vorlagen"), "w").close()

    # ----- Hilfen
    def _path(self, kind, oid):
        return os.path.join(self.base, kind, oid + ".json")

    def _notice(self, text):
        log.warning("Editor: %s", text)
        self.notices.append({"at": int(time.time()), "text": text})
        self.notices = self.notices[-20:]

    def _backup(self, kind, oid, path):
        if not os.path.exists(path):
            return
        stamp = f"{time.time_ns() // 1000:017d}"   # Mikrosekunden: Reihenfolge stimmt auch bei schnellen Speicherungen
        dst = os.path.join(self.base, "backup", f"{kind}-{oid}-{stamp}.json")
        try:
            with open(path, "rb") as a, open(dst, "wb") as b:
                b.write(a.read())
        except OSError:
            return
        old = sorted(glob.glob(os.path.join(self.base, "backup", f"{kind}-{oid}-*.json")))
        for p in old[:-BACKUP_KEEP]:
            try:
                os.remove(p)
            except OSError:
                pass

    def _load(self, kind, oid, validate):
        path = self._path(kind, oid)
        try:
            with open(path, encoding="utf-8") as f:
                return validate(json.load(f))
        except FileNotFoundError:
            return None
        except (ValueError, EditorError) as e:
            # defekt: beiseitelegen, letzte gute Sicherung nehmen
            bad = path + ".defekt"
            try:
                os.replace(path, bad)
            except OSError:
                pass
            for b in sorted(glob.glob(os.path.join(self.base, "backup", f"{kind}-{oid}-*.json")), reverse=True):
                try:
                    with open(b, encoding="utf-8") as f:
                        d = validate(json.load(f))
                    _atomic_write(path, d)
                    self._notice(f"{kind[:-1].capitalize()} {oid} war beschädigt ({e}) – Sicherung wiederhergestellt")
                    return d
                except (ValueError, EditorError, OSError):
                    continue
            self._notice(f"{kind[:-1].capitalize()} {oid} war beschädigt und ohne Sicherung – liegt als .defekt im Ordner")
            return None

    def _list(self, kind, validate):
        out = []
        for p in sorted(glob.glob(os.path.join(self.base, kind, "*.json"))):
            d = self._load(kind, os.path.basename(p)[:-5], validate)
            if d:
                out.append(d)
        return out

    # ----- Layouts
    def layouts(self):
        return self._list("layouts", validate_layout)

    def layout(self, lid):
        if not RE_LAYOUT_ID.match(lid or ""):
            return None
        return self._load("layouts", lid, validate_layout)

    def save_layout(self, data, expect_rev=None, keep_meta=False):
        """Speichern. expect_rev: Version, auf der die Aenderung beruht - ist die Datei inzwischen neuer
        (anderes Fenster, Abgleich mit dem Display), wird nichts ueberschrieben."""
        d = validate_layout(data)
        path = self._path("layouts", d["id"])
        cur = self.layout(d["id"])
        if cur and expect_rev is not None and cur["rev"] != expect_rev:
            raise EditorError(f"„{cur['name']}“ wurde inzwischen geändert (Version {cur['rev']}). Bitte neu laden.")
        if not keep_meta:
            d["rev"] = (cur["rev"] if cur else 0) + 1
            d["updated"] = int(time.time())
            d["by"] = self.pc
        _atomic_write(path, d)
        self._backup("layouts", d["id"], path)   # Verlauf: jede gespeicherte Fassung (die letzten 20)
        self.version += 1
        return d

    def delete_layout(self, lid):
        path = self._path("layouts", lid)
        if not RE_LAYOUT_ID.match(lid or "") or not os.path.exists(path):
            raise EditorError("Layout nicht gefunden")
        self._backup("layouts", lid, path)
        os.remove(path)
        p = self.profiles()
        changed = False
        for k, e in p["map"].items():
            if e.get("id") == lid:
                e.update({"id": "", "at": int(time.time()), "by": self.pc})
                changed = True
        if changed:
            self.save_profiles(p)
        self.version += 1

    def duplicate_layout(self, lid, name=None):
        src = self.layout(lid)
        if not src:
            raise EditorError("Layout nicht gefunden")
        d = copy.deepcopy(src)
        d["id"] = new_layout_id()
        d["name"] = (name or f"{src['name']} (Kopie)")[:40]
        d["rev"] = 0
        return self.save_layout(d)

    # ----- Themes
    def themes(self):
        return self._list("themes", validate_theme)

    def theme(self, tid):
        if not RE_THEME_ID.match(tid or ""):
            return None
        return self._load("themes", tid, validate_theme)

    def save_theme(self, data, keep_meta=False):
        d = validate_theme(data)
        path = self._path("themes", d["id"])
        cur = self.theme(d["id"])
        if not keep_meta:
            d["rev"] = (cur["rev"] if cur else 0) + 1
            d["updated"] = int(time.time())
        _atomic_write(path, d)
        self._backup("themes", d["id"], path)
        self.version += 1
        return d

    def delete_theme(self, tid):
        if tid == "T_nacht":
            raise EditorError("Das Standard-Theme „Nacht“ bleibt erhalten")
        path = self._path("themes", tid)
        if not os.path.exists(path):
            raise EditorError("Theme nicht gefunden")
        for l in self.layouts():
            if l.get("theme") == tid:
                raise EditorError(f"Theme wird noch von „{l['name']}“ benutzt")
        self._backup("themes", tid, path)
        os.remove(path)
        self.version += 1

    def new_theme_id(self):
        return "T_" + secrets.token_hex(4)

    # ----- Profile
    def profiles(self):
        path = os.path.join(self.base, "profiles.json")
        try:
            with open(path, encoding="utf-8") as f:
                return validate_profiles(json.load(f))
        except FileNotFoundError:
            return {"schema": SCHEMA, "rev": 0, "map": {}, "tabs": {}, "tabsAt": {}}
        except (ValueError, EditorError) as e:
            os.replace(path, path + ".defekt")
            self._notice(f"Profile waren beschädigt ({e}) – neu begonnen")
            return {"schema": SCHEMA, "rev": 0, "map": {}, "tabs": {}, "tabsAt": {}}

    def save_profiles(self, data, keep_meta=False):
        d = validate_profiles(data)
        cur = self.profiles()
        now = int(time.time())
        if not keep_meta:
            # geaenderte Eintraege bekommen Zeit + PC (fuer den Abgleich zwischen mehreren PCs)
            for k, e in d["map"].items():
                old = cur["map"].get(k)
                if not old or old.get("id") != e.get("id"):
                    e["at"], e["by"] = now, self.pc
                else:
                    e["at"], e["by"] = old.get("at", 0), old.get("by", "")
            for k in d["tabs"]:
                if cur["tabs"].get(k) != d["tabs"][k]:
                    d["tabsAt"][k] = now
                else:
                    d["tabsAt"][k] = cur.get("tabsAt", {}).get(k, 0)
            d["rev"] = cur["rev"] + 1
        path = os.path.join(self.base, "profiles.json")
        _atomic_write(path, d)
        self._backup("profiles", "p", path)
        self.version += 1
        return d

    # ----- Paletten / Einstellungen
    def palettes(self):
        try:
            with open(os.path.join(self.base, "palettes.json"), encoding="utf-8") as f:
                d = json.load(f)
            return [c for c in d if isinstance(c, str) and re.match(r"^#[0-9A-Fa-f]{6}$", c)][:48]
        except (OSError, ValueError):
            return []

    def save_palettes(self, cols):
        if not isinstance(cols, list):
            raise EditorError("Palette ungültig")
        cols = [c.upper() for c in cols if isinstance(c, str) and re.match(r"^#[0-9A-Fa-f]{6}$", c)][:48]
        _atomic_write(os.path.join(self.base, "palettes.json"), cols)
        return cols

    # ----- Synchronisationsstand
    def sync_state(self):
        try:
            with open(os.path.join(self.base, "sync.json"), encoding="utf-8") as f:
                return json.load(f)
        except (OSError, ValueError):
            return {"layouts": {}}

    def save_sync_state(self, s):
        _atomic_write(os.path.join(self.base, "sync.json"), s)

    # ----- Import / Export
    def export_bundle(self, layout_ids=None, theme_ids=None):
        ls = [l for l in self.layouts() if layout_ids is None or l["id"] in layout_ids]
        tids = set(theme_ids or []) | {l["theme"] for l in ls}
        ts = [t for t in self.themes() if t["id"] in tids]
        return {"sportdesk": "editor-export", "schema": SCHEMA, "exported": int(time.time()), "by": self.pc,
                "layouts": ls, "themes": ts}

    def import_bundle(self, data):
        """Layouts/Themes importieren. Gleiche ID vorhanden -> als neue Kopie (nie stilles Ueberschreiben)."""
        if not isinstance(data, dict) or data.get("sportdesk") != "editor-export":
            raise EditorError("Keine SportDesk-Exportdatei")
        if data.get("schema", 0) > SCHEMA:
            raise EditorError("Die Datei stammt aus einer neueren Editor-Version")
        themes = data.get("themes") or []
        layouts = data.get("layouts") or []
        if not isinstance(themes, list) or not isinstance(layouts, list) or len(layouts) > 100 or len(themes) > 100:
            raise EditorError("Exportdatei ungültig")
        # erst alles pruefen, dann speichern (alles oder nichts)
        vt = [validate_theme(t) for t in themes]
        vl = [validate_layout(l) for l in layouts]
        tmap, res = {}, {"layouts": [], "themes": []}
        for t in vt:
            if self.theme(t["id"]):
                cur = self.theme(t["id"])
                if cur["colors"] == t["colors"] and cur["radius"] == t["radius"] and cur["font"] == t["font"]:
                    continue
                nid = self.new_theme_id()
                tmap[t["id"]] = nid
                t = {**t, "id": nid, "name": (t["name"] + " (importiert)")[:30]}
            res["themes"].append(self.save_theme(t)["name"])
        for l in vl:
            l["theme"] = tmap.get(l["theme"], l["theme"])
            if self.layout(l["id"]):
                l = {**l, "id": new_layout_id(), "name": (l["name"] + " (importiert)")[:40]}
            l["rev"] = 0
            res["layouts"].append(self.save_layout(l)["name"])
        return res

    # ----- fuers Display
    def device_payload(self, layout):
        """Layout so, wie es das Display braucht: Theme eingebettet, Editor-Felder entfernt. Byte-genau stabil."""
        th = self.theme(layout.get("theme")) or self.theme("T_nacht") or default_themes()[0]
        d = {k: v for k, v in layout.items() if k not in ("snap", "grid")}
        d["widgets"] = [{k: v for k, v in w.items() if k not in ("locked", "name")} for w in layout["widgets"]]
        d["themeData"] = {"id": th["id"], "name": th["name"], "colors": th["colors"], "radius": th["radius"],
                          "font": th["font"], "reduceMotion": th["reduceMotion"]}
        return json.dumps(d, ensure_ascii=False, separators=(",", ":"), sort_keys=True).encode("utf-8")

    def fonts_for(self, layout):
        """Schriftdateien, die ein Layout am Display braucht."""
        th = self.theme(layout.get("theme")) or {}
        fams = font_families()
        need = {"FontAwesome", "Montserrat-Medium", "Montserrat-Bold"}
        base = th.get("font") or "Montserrat"

        def add(fam, wt):
            fam = fam or base
            if fam == "System" or fam not in fams:
                return
            ws = fams[fam]
            for w in (wt, "Medium", "Regular", "Bold"):
                if w in ws:
                    need.add(f"{fam}-{w}")
                    return
        for w in layout["widgets"]:
            s = w.get("style") or {}
            add(s.get("font"), s.get("weight", "Bold"))
            add(s.get("font"), s.get("weight2", "Medium"))
        return {n for n in need if font_path(n)}
