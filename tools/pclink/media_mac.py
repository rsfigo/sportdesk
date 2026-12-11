"""Musik auf dem Mac ueber AppleScript (offizielle Skript-Schnittstelle von Spotify und Apple Music).

Liefert Titel, Interpret, Album, Cover, Position, Dauer und steuert Zurueck / Play-Pause / Weiter.
macOS fragt beim ersten Mal, ob das Terminal Spotify bzw. Musik steuern darf -> erlauben.
Browser (YouTube Music ...) gibt macOS ueber keine offizielle Schnittstelle heraus.
"""
import asyncio
import time
import logging
import os
import tempfile
import urllib.request

from textutil import display_text

log = logging.getLogger("media")
SEP = "\x1f"   # Feldtrenner in der AppleScript-Ausgabe
ART_FILE = os.path.join(tempfile.gettempdir(), "sportdesk_cover.dat")

# Beide Player liefern dieselben Felder; Spotify: Dauer in ms, Apple Music: in Sekunden.
# "is running" startet die App nicht.
_STATE = '''
set sep to ASCII character 31
if application "{app}" is running then
  tell application "{app}"
    set pstate to player state as text
    if pstate is "stopped" then return "none"
    set trk to current track
    return pstate & sep & (name of trk) & sep & (artist of trk) & sep & (album of trk) & sep & (duration of trk) & sep & (player position) & sep & {art}
  end tell
end if
return "none"
'''
_ART_SPOTIFY = '(artwork url of trk)'
_ART_MUSIC = '""'

# Apple Music: Cover als Rohdaten in eine Datei schreiben
_MUSIC_ART = '''
tell application "Music"
  set d to raw data of artwork 1 of current track
end tell
set f to open for access (POSIX file "{path}") with write permission
set eof f to 0
write d to f
close access f
return "ok"
'''

PLAYERS = [
    ("Spotify", _STATE.format(app="Spotify", art=_ART_SPOTIFY), 1),       # Dauer in ms
    ("Music", _STATE.format(app="Music", art=_ART_MUSIC), 1000),          # Dauer in s
]
APP_NAMES = {"Spotify": "Spotify", "Music": "Apple Music"}
COMMANDS = {"pp": "playpause", "next": "next track", "prev": "previous track"}


async def osascript(script, timeout=5):
    p = await asyncio.create_subprocess_exec(
        "osascript", "-e", script,
        stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.PIPE)
    try:
        out, err = await asyncio.wait_for(p.communicate(), timeout)
    except asyncio.TimeoutError:
        p.kill()
        raise RuntimeError("osascript: Zeitueberschreitung")
    if p.returncode != 0:
        raise RuntimeError(err.decode("utf-8", "replace").strip())
    return out.decode("utf-8", "replace").rstrip("\n")


def _num(s):
    try:
        return float(s.replace(",", "."))   # deutsches macOS gibt Kommazahlen aus
    except ValueError:
        return 0.0


class Media:
    def __init__(self):
        self.player = None          # aktiver Player ("Spotify"/"Music")
        self.cur = None             # zuletzt gelesener Zustand des aktiven Players
        self.cur_at = 0.0
        self.warned = set()
        self.on_change = None       # macOS meldet keine Aenderungen -> pclink fragt regelmaessig ab

    async def init(self):
        pass

    async def _read(self, app, script, dur_scale):
        # erst pruefen, ob der Player laeuft: spart osascript-Aufrufe und vermeidet die
        # Rueckfrage "Wo ist Spotify?", falls die App gar nicht installiert ist
        p = await asyncio.create_subprocess_exec("pgrep", "-xq", app)
        if await p.wait() != 0:
            return None
        try:
            out = await osascript(script, timeout=1.5)   # Spotify haengt manchmal - nicht 5 s blockieren
        except RuntimeError as e:
            if self.cur and self.cur["app"] == app and time.monotonic() - self.cur_at < 5:
                # Haenger oder Fehler mitten im Titelwechsel: letzten Stand behalten statt die Anzeige zu leeren
                log.debug("%s kurz nicht lesbar (%s) - letzter Stand bleibt", app, e)
                return self.cur
            if app not in self.warned:   # z.B. Automation-Zugriff nicht erlaubt
                self.warned.add(app)
                log.warning("%s nicht lesbar: %s", app, e)
            return None
        if out == "none" or SEP not in out:
            return None
        f = out.split(SEP)
        if len(f) < 7:
            return None
        st, title, artist, album, dur, pos, art = f[:7]
        return {
            "app": app, "st": "play" if st == "playing" else "pause",
            "ti": title, "ar": artist, "al": album,
            "dur": int(_num(dur) * dur_scale), "pos": int(_num(pos) * 1000), "art": art,
        }

    async def poll(self):
        """-> Zustand {"t":"media",...} ohne Cover (das laedt pclink.py getrennt ueber cover_bytes)."""
        found = []
        for app, script, scale in PLAYERS:
            s = await self._read(app, script, scale)
            if s:
                found.append(s)
        if not found:
            self.player = None
            self.cur = None
            return {"t": "media", "st": "none"}
        # spielender Player zuerst, sonst der zuletzt aktive
        found.sort(key=lambda s: (s["st"] != "play", s["app"] != self.player))
        s = found[0]
        self.player = s["app"]
        if s is not self.cur:
            self.cur = s
            self.cur_at = time.monotonic()

        dur, pos = max(0, s["dur"]), max(0, s["pos"])
        if dur and pos > dur:
            pos = dur
        return {"t": "media", "st": s["st"], "ti": display_text(s["ti"], 120), "ar": display_text(s["ar"], 120),
                "al": display_text(s["al"], 120), "app": APP_NAMES.get(s["app"], s["app"]), "pos": pos, "dur": dur}

    async def cover_bytes(self):
        """Cover des aktuellen Titels (Spotify: Bild-URL aus den Metadaten, Musik: Bilddaten der App)."""
        s = self.cur
        if not s:
            return None
        if s["app"] == "Spotify":
            # die Bild-URL kommt zusammen mit dem Titel - frisch lesen, falls sie beim Wechsel noch fehlte
            if not s["art"].startswith("https://"):
                fresh = await self._read("Spotify", PLAYERS[0][1], PLAYERS[0][2])
                if fresh and fresh["ti"] == s["ti"]:
                    s = fresh
            url = s["art"]
            if not url.startswith("https://"):
                return None
            loop = asyncio.get_running_loop()
            return await loop.run_in_executor(None, lambda: urllib.request.urlopen(url, timeout=5).read())
        await osascript(_MUSIC_ART.format(path=ART_FILE))
        with open(ART_FILE, "rb") as fh:
            return fh.read()

    async def command(self, action):
        verb = COMMANDS.get(action)
        if not verb or not self.player:
            return
        try:
            await osascript(f'tell application "{self.player}" to {verb}')
        except RuntimeError as e:
            log.warning("Steuerbefehl %s fehlgeschlagen: %s", action, e)
