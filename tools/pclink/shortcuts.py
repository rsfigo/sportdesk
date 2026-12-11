"""Shortcuts fuer den Touch-Tab: Liste speichern, pruefen und Aktionen auf diesem PC ausfuehren.

Sicherheit:
- Das Display schickt nur IDs ("sc_run" + id). Was eine ID ausloest, steht ausschliesslich in der Liste auf
  diesem PC (~/.sportdesk/shortcuts.json), die nur die Shortcut-App auf 127.0.0.1 aendern kann.
- Nur feste Aktionstypen (ACTION_TYPES). Es gibt keinen "beliebigen Befehl": Programme werden ohne Shell
  gestartet (Argumentliste), Tasten nur aus einer festen Tastenliste, URLs nur http/https.
- Jeder Shortcut kann eine Bestaetigung auf dem Display verlangen; kritische Aktionen (Sperren, Programm
  schliessen) verlangen sie standardmaessig.
"""
import asyncio
import json
import logging
import os
import re
import secrets
import shlex
import subprocess
import sys
import time
import webbrowser

log = logging.getLogger("shortcuts")

WIN = sys.platform == "win32"
MAC = sys.platform == "darwin"

CONFIG_DIR = os.path.join(os.path.expanduser("~"), ".sportdesk")
CONFIG_FILE = os.path.join(CONFIG_DIR, "shortcuts.json")
MAX_ITEMS = 60

# Symbol-Name -> FontAwesome-Codepunkt. Muss zu tools/make_fonts.py (ICONS) passen, sonst bleibt der Knopf leer.
ICONS = {
    "keyboard": 0xF11C, "play": 0xF04B, "pause": 0xF04C, "prev": 0xF048, "next": 0xF051, "music": 0xF001,
    "headphones": 0xF025, "vol-up": 0xF028, "vol-down": 0xF027, "vol-mute": 0xF6A9, "mic": 0xF130,
    "mic-off": 0xF131, "lock": 0xF023, "power": 0xF011, "moon": 0xF186, "sun": 0xF185, "desktop": 0xF108,
    "window": 0xF2D0, "expand": 0xF065, "terminal": 0xF120, "code": 0xF121, "bolt": 0xF0E7, "folder": 0xF07B,
    "gamepad": 0xF11B, "camera": 0xF030, "image": 0xF03E, "video": 0xF03D, "rocket": 0xF135,
    "envelope": 0xF0E0, "comment": 0xF075, "globe": 0xF0AC, "search": 0xF002, "copy": 0xF0C5, "paste": 0xF0EA,
    "edit": 0xF044, "tasks": 0xF0AE, "calc": 0xF1EC, "gear": 0xF013, "sync": 0xF021, "home": 0xF015,
    "star": 0xF005, "heart": 0xF004, "trash": 0xF1F8, "sign-out": 0xF2F5, "user": 0xF007, "clock": 0xF017,
    "calendar": 0xF073, "discord": 0xF392, "spotify": 0xF1BC, "chrome": 0xF268, "firefox": 0xF269,
    "edge": 0xF282, "steam": 0xF1B6, "windows": 0xF17A, "apple": 0xF179, "twitch": 0xF1E8,
    "youtube": 0xF167, "slack": 0xF198, "github": 0xF09B, "robot": 0xF544, "football": 0xF1E3,
}

# erlaubte Tasten fuer Tastenkombinationen (klein geschrieben)
MODIFIERS = ["ctrl", "shift", "alt", "win"]   # "win" = Windows-Taste bzw. Cmd am Mac
NAMED_KEYS = ["esc", "enter", "tab", "space", "backspace", "delete", "insert", "home", "end", "pageup",
              "pagedown", "up", "down", "left", "right", "printscreen", "pause"] + [f"f{i}" for i in range(1, 25)]
KEYS = set(MODIFIERS) | set(NAMED_KEYS) | set("abcdefghijklmnopqrstuvwxyz0123456789") | set(",.-+#/;'[]\\=`")

MEDIA_ACTIONS = {"pp": "Play / Pause", "next": "Nächster Titel", "prev": "Vorheriger Titel"}
SYSTEM_ACTIONS = {
    "vol_up": "Lauter", "vol_down": "Leiser", "vol_mute": "Ton aus/an", "mic_mute": "Mikrofon aus/an",
    "lock": "PC sperren", "display_off": "Bildschirm aus",
}
ACTION_TYPES = {
    "keys": "Tastenkombination",
    "app_open": "Programm starten",
    "app_focus": "Programm in den Vordergrund",
    "app_close": "Programm schließen",
    "url": "Webseite öffnen",
    "media": "Musik",
    "system": "System",
}
CONFIRM_DEFAULT = {"app_close"}
CONFIRM_SYSTEM = {"lock"}

COLOR_RE = re.compile(r"^[0-9A-Fa-f]{6}$")


class ShortcutError(Exception):
    pass


# ---------- Liste ----------
def default_config():
    return {
        "version": 1,
        "categories": ["Medien", "System", "Apps"],
        "items": [
            {"id": "pp", "name": "Play/Pause", "icon": "play", "color": "3A8DFF", "category": "Medien",
             "action": {"type": "media", "media": "pp"}, "confirm": False},
            {"id": "next", "name": "Weiter", "icon": "next", "color": "2A3148", "category": "Medien",
             "action": {"type": "media", "media": "next"}, "confirm": False},
            {"id": "volup", "name": "Lauter", "icon": "vol-up", "color": "2A3148", "category": "System",
             "action": {"type": "system", "system": "vol_up"}, "confirm": False},
            {"id": "voldn", "name": "Leiser", "icon": "vol-down", "color": "2A3148", "category": "System",
             "action": {"type": "system", "system": "vol_down"}, "confirm": False},
            {"id": "lock", "name": "Sperren", "icon": "lock", "color": "E04050", "category": "System",
             "action": {"type": "system", "system": "lock"}, "confirm": True},
        ],
    }


def _clean_str(v, limit):
    return str(v or "").replace("\n", " ").replace("\r", " ").strip()[:limit]


def parse_combo(combo):
    """"Ctrl + Shift + Esc" -> ["ctrl", "shift", "esc"]; nur bekannte Tasten, mindestens eine Nicht-Modifier-Taste
    (oder nur die Windows-Taste)."""
    parts = [p.strip().lower() for p in str(combo).replace(" ", "").split("+") if p.strip()]
    alias = {"control": "ctrl", "strg": "ctrl", "cmd": "win", "command": "win", "meta": "win", "super": "win",
             "option": "alt", "opt": "alt", "escape": "esc", "return": "enter", "del": "delete", "entf": "delete",
             "plus": "+", "ins": "insert", "pgup": "pageup", "pgdn": "pagedown", "druck": "printscreen"}
    parts = [alias.get(p, p) for p in parts]
    if not parts or len(parts) > 5:
        raise ShortcutError("Tastenkombination fehlt")
    for p in parts:
        if p not in KEYS:
            raise ShortcutError(f"Unbekannte Taste: {p}")
    mods = [p for p in parts if p in MODIFIERS]
    keys = [p for p in parts if p not in MODIFIERS]
    if len(keys) > 1:
        raise ShortcutError("Nur eine Taste plus Ctrl/Shift/Alt/Win")
    if not keys and mods != ["win"]:
        raise ShortcutError("Es fehlt eine Taste zu den Modifikatoren")
    return [m for m in MODIFIERS if m in mods] + keys


def validate_action(a):
    if not isinstance(a, dict):
        raise ShortcutError("Aktion fehlt")
    t = a.get("type")
    if t not in ACTION_TYPES:
        raise ShortcutError("Unbekannter Aktionstyp")
    out = {"type": t}
    if t == "keys":
        out["keys"] = "+".join(parse_combo(a.get("keys", "")))
    elif t in ("app_open", "app_focus", "app_close"):
        app = _clean_str(a.get("app"), 300)
        if not app:
            raise ShortcutError("Programm fehlt")
        out["app"] = app
        if t == "app_open":
            args = _clean_str(a.get("args"), 500)
            try:
                shlex.split(args, posix=not WIN)
            except ValueError:
                raise ShortcutError("Parameter: Anführungszeichen nicht geschlossen")
            out["args"] = args
    elif t == "url":
        url = _clean_str(a.get("url"), 500)
        if not re.match(r"^https?://[^\s]+$", url):
            raise ShortcutError("Nur Adressen mit http:// oder https://")
        out["url"] = url
    elif t == "media":
        if a.get("media") not in MEDIA_ACTIONS:
            raise ShortcutError("Unbekannte Musik-Aktion")
        out["media"] = a["media"]
    elif t == "system":
        if a.get("system") not in SYSTEM_ACTIONS:
            raise ShortcutError("Unbekannte System-Aktion")
        out["system"] = a["system"]
    return out


def validate_config(cfg):
    """Liste aus der App pruefen und normalisieren. Wirft ShortcutError mit verstaendlicher Meldung."""
    if not isinstance(cfg, dict):
        raise ShortcutError("Ungültige Liste")
    cats = []
    for c in cfg.get("categories") or []:
        c = _clean_str(c, 24)
        if c and c not in cats:
            cats.append(c)
    items, ids = [], set()
    for i, it in enumerate((cfg.get("items") or [])[:MAX_ITEMS]):
        if not isinstance(it, dict):
            continue
        name = _clean_str(it.get("name"), 32)
        if not name:
            raise ShortcutError(f"Shortcut {i + 1}: Name fehlt")
        try:
            action = validate_action(it.get("action"))
        except ShortcutError as e:
            raise ShortcutError(f"{name}: {e}")
        sid = re.sub(r"[^A-Za-z0-9_-]", "", str(it.get("id") or ""))[:16] or secrets.token_hex(4)
        while sid in ids:
            sid = secrets.token_hex(4)
        ids.add(sid)
        icon = it.get("icon") if it.get("icon") in ICONS else "keyboard"
        color = str(it.get("color") or "2A3148").lstrip("#")
        if not COLOR_RE.match(color):
            color = "2A3148"
        cat = _clean_str(it.get("category"), 24)
        if cat and cat not in cats:
            cats.append(cat)
        items.append({"id": sid, "name": name, "icon": icon, "color": color.upper(), "category": cat,
                      "action": action, "confirm": bool(it.get("confirm"))})
    return {"version": 1, "categories": cats, "items": items}


class Shortcuts:
    def __init__(self, media=None, on_media=None):
        self.media = media
        self.on_media = on_media     # nach Musikbefehl: pclink fragt den Player kurz im Schnelltakt ab
        self.cfg = None
        self.mtime = 0
        self.mic_restore = None
        self.load()

    def load(self):
        try:
            with open(CONFIG_FILE, encoding="utf-8") as f:
                self.cfg = validate_config(json.load(f))
            self.mtime = os.path.getmtime(CONFIG_FILE)
        except FileNotFoundError:
            self.cfg = default_config()
            self.save(self.cfg)
        except (ValueError, ShortcutError) as e:
            log.warning("Shortcut-Liste fehlerhaft (%s) - Sicherung bleibt liegen, starte mit Beispielen", e)
            try:
                os.replace(CONFIG_FILE, CONFIG_FILE + ".defekt")
            except OSError:
                pass
            self.cfg = default_config()
            self.save(self.cfg)

    def save(self, cfg):
        cfg = validate_config(cfg)
        os.makedirs(CONFIG_DIR, exist_ok=True)
        if os.path.exists(CONFIG_FILE):
            try:
                os.replace(CONFIG_FILE, CONFIG_FILE + ".bak")
            except OSError:
                pass
        tmp = CONFIG_FILE + ".tmp"
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump(cfg, f, ensure_ascii=False, indent=2)
        os.replace(tmp, CONFIG_FILE)
        self.cfg = cfg
        self.mtime = os.path.getmtime(CONFIG_FILE)
        return cfg

    def changed_on_disk(self):
        """Datei von Hand geaendert? Dann neu laden."""
        try:
            m = os.path.getmtime(CONFIG_FILE)
        except OSError:
            return False
        if m != self.mtime:
            self.load()
            return True
        return False

    def display_msg(self):
        items = [{"id": it["id"], "n": it["name"], "ic": ICONS.get(it["icon"], ICONS["keyboard"]),
                  "c": it["color"], "cat": it["category"],
                  "cf": 1 if it["confirm"] else 0} for it in self.cfg["items"]]
        return {"t": "sc", "cats": self.cfg["categories"], "items": items}

    def find(self, sid):
        for it in self.cfg["items"]:
            if it["id"] == sid:
                return it
        return None

    def move(self, sid, d):
        items = list(self.cfg["items"])
        for i, it in enumerate(items):
            if it["id"] == sid:
                j = max(0, min(len(items) - 1, i + (1 if d > 0 else -1)))
                items[i], items[j] = items[j], items[i]
                self.save(dict(self.cfg, items=items))
                return True
        return False

    def delete(self, sid):
        items = [it for it in self.cfg["items"] if it["id"] != sid]
        if len(items) == len(self.cfg["items"]):
            return False
        self.save(dict(self.cfg, items=items))
        return True

    # ---------- Ausfuehren ----------
    async def run(self, sid=None, action=None):
        """Shortcut (per ID aus der Liste) oder - aus der App zum Testen - eine gepruefte Aktion ausfuehren."""
        if action is None:
            it = self.find(sid)
            if not it:
                raise ShortcutError("Shortcut nicht mehr vorhanden")
            action = it["action"]
        a = validate_action(action)
        t = a["type"]
        log.info("Shortcut: %s %s", t, {k: v for k, v in a.items() if k != "type"})
        if t == "media":
            if not self.media:
                raise ShortcutError("Musik nicht verfügbar")
            await self.media.command(a["media"])
            if self.on_media:
                self.on_media()
        elif t == "keys":
            await asyncio.get_running_loop().run_in_executor(None, send_keys, a["keys"].split("+"))
        elif t == "url":
            webbrowser.open(a["url"])
        elif t == "app_open":
            await _run_detached(_open_cmd(a["app"], a.get("args", "")))
        elif t == "app_focus":
            await focus_app(a["app"])
        elif t == "app_close":
            await close_app(a["app"])
        elif t == "system":
            await self.system(a["system"])

    async def system(self, what):
        if MAC:
            scripts = {
                "vol_up": "set volume output volume ((output volume of (get volume settings)) + 6)",
                "vol_down": "set volume output volume ((output volume of (get volume settings)) - 6)",
                "vol_mute": "set volume output muted (not (output muted of (get volume settings)))",
            }
            if what in scripts:
                await _osascript(scripts[what])
            elif what == "mic_mute":
                cur = int(await _osascript("input volume of (get volume settings)") or 0)
                if cur > 0:
                    self.mic_restore = cur
                    await _osascript("set volume input volume 0")
                else:
                    await _osascript(f"set volume input volume {self.mic_restore or 75}")
            elif what == "lock":
                # Ctrl+Cmd+Q = Bildschirm sperren (braucht Bedienungshilfen-Zugriff); sonst Display aus
                try:
                    await asyncio.get_running_loop().run_in_executor(None, send_keys, ["ctrl", "win", "q"])
                except ShortcutError:
                    await _run_detached(["pmset", "displaysleepnow"])
            elif what == "display_off":
                await _run_detached(["pmset", "displaysleepnow"])
        elif WIN:
            await asyncio.get_running_loop().run_in_executor(None, _win_system, what)
        else:
            raise ShortcutError("Nicht unterstützt")


# ---------- Hilfen je Betriebssystem ----------
async def _osascript(script, timeout=5):
    p = await asyncio.create_subprocess_exec("osascript", "-e", script, stdout=asyncio.subprocess.PIPE,
                                             stderr=asyncio.subprocess.PIPE)
    try:
        out, err = await asyncio.wait_for(p.communicate(), timeout)
    except asyncio.TimeoutError:
        p.kill()
        raise ShortcutError("Zeitüberschreitung")
    if p.returncode != 0:
        msg = err.decode(errors="replace").strip()
        if "1002" in msg or "not allowed" in msg.lower() or "nicht erlaubt" in msg.lower():
            raise ShortcutError("Zugriff fehlt: Systemeinstellungen > Datenschutz > Bedienungshilfen")
        raise ShortcutError(msg[:120] or "AppleScript-Fehler")
    return out.decode(errors="replace").strip()


def _as_str(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def _open_cmd(app, args):
    argv = shlex.split(args, posix=not WIN) if args else []
    if MAC:
        cmd = ["open", app] if app.startswith("/") else ["open", "-a", app]
        return cmd + (["--args"] + argv if argv else [])
    return [app] + argv


async def _run_detached(cmd):
    """Programm ohne Shell starten, nicht auf das Ende warten."""
    def start():
        kw = {"stdin": subprocess.DEVNULL, "stdout": subprocess.DEVNULL, "stderr": subprocess.DEVNULL}
        if WIN and cmd[0].lower().endswith((".lnk", ".url")):
            os.startfile(cmd[0])   # Startmenue-Verknuepfung (aus der Programmliste der App)
            return
        if WIN:
            try:
                kw["creationflags"] = subprocess.DETACHED_PROCESS | subprocess.CREATE_NEW_PROCESS_GROUP
                subprocess.Popen(cmd, **kw)
            except FileNotFoundError:
                # Programmname ohne Pfad (z. B. "spotify"): ueber die Windows-Startlogik oeffnen (App-Pfade,
                # Startmenue-Verknuepfungen). Parameter gehen dabei nicht mit.
                if len(cmd) == 1:
                    os.startfile(cmd[0])
                else:
                    raise ShortcutError(f"Programm nicht gefunden: {cmd[0]}")
        else:
            p = subprocess.Popen(cmd, start_new_session=True, **kw)
            if MAC:   # "open" meldet Fehler sofort (App nicht gefunden)
                try:
                    if p.wait(timeout=3) != 0:
                        raise ShortcutError(f"Programm nicht gefunden: {cmd[2] if cmd[1] == '-a' else cmd[1]}")
                except subprocess.TimeoutExpired:
                    pass
    await asyncio.get_running_loop().run_in_executor(None, start)


async def focus_app(app):
    if MAC:
        await _osascript(f"tell application {_as_str(app)} to activate")
    elif WIN:
        await asyncio.get_running_loop().run_in_executor(None, _win_focus, app)


async def close_app(app):
    if MAC:
        await _osascript(f"tell application {_as_str(app)} to quit")
    elif WIN:
        exe = os.path.basename(app)
        if not exe.lower().endswith(".exe"):
            exe += ".exe"
        # ohne /F: Programm bekommt die normale Aufforderung zum Beenden (ungespeicherte Arbeit fragt nach)
        r = await asyncio.get_running_loop().run_in_executor(
            None, lambda: subprocess.run(["taskkill", "/IM", exe], capture_output=True, text=True,
                                         creationflags=subprocess.CREATE_NO_WINDOW))
        if r.returncode != 0:
            raise ShortcutError(f"{exe} läuft nicht")


# ---------- Tastatur ----------
def send_keys(parts):
    if MAC:
        _mac_keys(parts)
    elif WIN:
        _win_keys(parts)
    else:
        raise ShortcutError("Nicht unterstützt")


MAC_KEYCODES = {"esc": 53, "enter": 36, "tab": 48, "space": 49, "backspace": 51, "delete": 117, "home": 115,
                "end": 119, "pageup": 116, "pagedown": 121, "up": 126, "down": 125, "left": 123, "right": 124,
                "f1": 122, "f2": 120, "f3": 99, "f4": 118, "f5": 96, "f6": 97, "f7": 98, "f8": 100, "f9": 101,
                "f10": 109, "f11": 103, "f12": 111, "f13": 105, "f14": 107, "f15": 113, "f16": 106, "f17": 64,
                "f18": 79, "f19": 80, "f20": 90}


def _mac_keys(parts):
    mods = {"ctrl": "control down", "shift": "shift down", "alt": "option down", "win": "command down"}
    using = [mods[p] for p in parts if p in mods]
    keys = [p for p in parts if p not in mods]
    if not keys:
        raise ShortcutError("Am Mac braucht es eine Taste zur Cmd-Taste")
    k = keys[0]
    if k in MAC_KEYCODES:
        what = f"key code {MAC_KEYCODES[k]}"
    elif len(k) == 1:
        what = f"keystroke {_as_str(k)}"
    else:
        raise ShortcutError(f"Taste {k} gibt es am Mac nicht")
    script = f'tell application "System Events" to {what}' + (" using {" + ", ".join(using) + "}" if using else "")
    r = subprocess.run(["osascript", "-e", script], capture_output=True, text=True, timeout=5)
    if r.returncode != 0:
        msg = r.stderr.strip()
        if "1002" in msg or "not allowed" in msg.lower() or "-25211" in msg:
            raise ShortcutError("Bedienungshilfen-Zugriff fehlt (Systemeinstellungen > Datenschutz > Bedienungshilfen)")
        raise ShortcutError(msg[:120])


WIN_VK = {"ctrl": 0x11, "shift": 0x10, "alt": 0x12, "win": 0x5B, "esc": 0x1B, "enter": 0x0D, "tab": 0x09,
          "space": 0x20, "backspace": 0x08, "delete": 0x2E, "insert": 0x2D, "home": 0x24, "end": 0x23,
          "pageup": 0x21, "pagedown": 0x22, "up": 0x26, "down": 0x28, "left": 0x25, "right": 0x27,
          "printscreen": 0x2C, "pause": 0x13, ",": 0xBC, ".": 0xBE, "-": 0xBD, "+": 0xBB, "#": 0xBF,
          "/": 0xBF, ";": 0xBA, "'": 0xDE, "[": 0xDB, "]": 0xDD, "\\": 0xDC, "=": 0xBB, "`": 0xC0}
WIN_VK.update({f"f{i}": 0x6F + i for i in range(1, 25)})
WIN_EXTENDED = {0x2E, 0x2D, 0x24, 0x23, 0x21, 0x22, 0x26, 0x28, 0x25, 0x27, 0x5B, 0x2C}


def _win_vk(k):
    if k in WIN_VK:
        return WIN_VK[k]
    if len(k) == 1 and k.isalnum():
        return ord(k.upper())
    raise ShortcutError(f"Unbekannte Taste: {k}")


def _win_keys(parts, vks=None):
    import ctypes
    user32 = ctypes.windll.user32
    vks = vks or [_win_vk(p) for p in parts]
    for vk in vks:
        user32.keybd_event(vk, 0, 1 if vk in WIN_EXTENDED else 0, 0)
        time.sleep(0.01)
    for vk in reversed(vks):
        user32.keybd_event(vk, 0, (1 if vk in WIN_EXTENDED else 0) | 2, 0)   # KEYEVENTF_KEYUP
        time.sleep(0.01)


def _win_system(what):
    import ctypes
    if what == "vol_up":
        _win_keys([], [0xAF])
    elif what == "vol_down":
        _win_keys([], [0xAE])
    elif what == "vol_mute":
        _win_keys([], [0xAD])
    elif what == "lock":
        if not ctypes.windll.user32.LockWorkStation():
            raise ShortcutError("Sperren fehlgeschlagen")
    elif what == "display_off":
        ctypes.windll.user32.PostMessageW(0xFFFF, 0x0112, 0xF170, 2)   # HWND_BROADCAST, WM_SYSCOMMAND, SC_MONITORPOWER, aus
    elif what == "mic_mute":
        try:
            from pycaw.pycaw import AudioUtilities, IAudioEndpointVolume
            from comtypes import CLSCTX_ALL, CoInitialize
            CoInitialize()
            mic = AudioUtilities.GetMicrophone()
            vol = mic.Activate(IAudioEndpointVolume._iid_, CLSCTX_ALL, None)
            from ctypes import POINTER, cast
            ep = cast(vol, POINTER(IAudioEndpointVolume))
            ep.SetMute(0 if ep.GetMute() else 1, None)
        except ImportError:
            raise ShortcutError("Paket pycaw fehlt (pip install -r requirements-win.txt)")


def _win_focus(app):
    """Fenster des Programms (Name der .exe oder Teil des Fenstertitels) nach vorn holen."""
    import ctypes
    from ctypes import wintypes
    user32 = ctypes.windll.user32
    kernel32 = ctypes.windll.kernel32
    want = os.path.basename(app).lower().removesuffix(".exe")
    found = []

    def proc_name(hwnd):
        pid = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        h = kernel32.OpenProcess(0x1000, False, pid.value)   # PROCESS_QUERY_LIMITED_INFORMATION
        if not h:
            return ""
        try:
            buf = ctypes.create_unicode_buffer(512)
            size = wintypes.DWORD(512)
            if kernel32.QueryFullProcessImageNameW(h, 0, buf, ctypes.byref(size)):
                return os.path.basename(buf.value).lower().removesuffix(".exe")
        finally:
            kernel32.CloseHandle(h)
        return ""

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def cb(hwnd, _):
        if not user32.IsWindowVisible(hwnd) or user32.GetWindowTextLengthW(hwnd) == 0:
            return True
        buf = ctypes.create_unicode_buffer(256)
        user32.GetWindowTextW(hwnd, buf, 256)
        # Programmname zaehlt vor dem Fenstertitel (sonst gewinnt z. B. ein Browser-Tab "Claude")
        if proc_name(hwnd) == want:
            found.insert(0, hwnd)
            return False
        if want in buf.value.lower():
            found.append(hwnd)
        return True

    user32.EnumWindows(cb, 0)
    if not found:
        raise ShortcutError(f"Kein Fenster von {app}")
    hwnd = found[0]
    user32.ShowWindow(hwnd, 9)   # SW_RESTORE
    # Windows erlaubt SetForegroundWindow nur mit kurzer Alt-Taste davor
    user32.keybd_event(0x12, 0, 0, 0)
    user32.keybd_event(0x12, 0, 2, 0)
    user32.SetForegroundWindow(hwnd)
