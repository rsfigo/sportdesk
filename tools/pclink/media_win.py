"""Musik ueber die offizielle Windows-Medien-API (GlobalSystemMediaTransportControls).

Funktioniert mit allen Playern, die sich bei Windows anmelden: Spotify, Chrome/Edge (YouTube Music,
YouTube), Apple Music, VLC, ... Ermittelt Titel, Interpret, Album, Cover, Position, Dauer und steuert
Zurueck / Play-Pause / Weiter.
"""
import datetime
import logging

from winrt.windows.media.control import (
    GlobalSystemMediaTransportControlsSessionManager as Manager,
    GlobalSystemMediaTransportControlsSessionPlaybackStatus as Status,
)
from winrt.windows.storage.streams import Buffer, DataReader, InputStreamOptions

from textutil import display_text

log = logging.getLogger("media")

APP_NAMES = {"spotify": "Spotify", "chrome": "Chrome", "msedge": "Edge", "firefox": "Firefox",
             "vlc": "VLC", "applemusic": "Apple Music", "itunes": "iTunes", "zune": "Medienwiedergabe",
             "deezer": "Deezer", "tidal": "TIDAL", "youtube": "YouTube Music"}


def app_name(aumid):
    a = (aumid or "").lower()
    for k, v in APP_NAMES.items():
        if k in a:
            return v
    return aumid.split("!")[0].split(".")[0] if aumid else ""


class Media:
    def __init__(self):
        self.mgr = None
        self.session = None
        self.on_change = None       # von pclink gesetzt: bei Aenderungen sofort neu abfragen
        self.watched = set()

    async def init(self):
        self.mgr = await Manager.request_async()
        try:   # Player gestartet/beendet oder gewechselt -> sofort neu abfragen
            self.mgr.add_current_session_changed(lambda *_: self.on_change and self.on_change())
            self.mgr.add_sessions_changed(lambda *_: self.on_change and self.on_change())
        except Exception as e:
            log.debug("Ereignisse nicht verfuegbar: %s", e)

    def _pick_session(self):
        sessions = list(self.mgr.get_sessions())
        if not sessions:
            return None
        cur = self.mgr.get_current_session()

        def playing(s):
            try:
                return s.get_playback_info().playback_status == Status.PLAYING
            except Exception:
                return False

        if cur and playing(cur):
            return cur
        for s in sessions:
            if playing(s):
                return s
        return cur or sessions[0]

    async def _read_cover(self, props):
        ref = props.thumbnail
        if ref is None:
            return None
        stream = await ref.open_read_async()
        size = int(stream.size)
        if size <= 0 or size > 5_000_000:
            return None
        buf = Buffer(size)
        await stream.read_async(buf, size, InputStreamOptions.READ_AHEAD)
        reader = DataReader.from_buffer(buf)
        data = bytearray(buf.length)
        reader.read_bytes(data)
        return bytes(data)

    def _watch(self, s):
        """Windows meldet Titel- und Statuswechsel als Ereignis -> pclink fragt sofort ab statt auf den Takt zu warten."""
        if s is None or self.on_change is None:
            return
        sid = s.source_app_user_model_id
        if sid in self.watched:
            return
        try:
            s.add_media_properties_changed(lambda *_: self.on_change())
            s.add_playback_info_changed(lambda *_: self.on_change())
            self.watched.add(sid)
        except Exception as e:
            log.debug("Ereignisse nicht verfuegbar: %s", e)

    async def poll(self):
        """-> Zustand {"t":"media",...} ohne Cover (das laedt pclink.py getrennt ueber cover_bytes)."""
        if not self.mgr:
            await self.init()
        s = self._pick_session()
        self.session = s
        if s is None:
            return {"t": "media", "st": "none"}
        self._watch(s)
        try:
            props = await s.try_get_media_properties_async()
            pb = s.get_playback_info()
            tl = s.get_timeline_properties()
        except Exception as e:
            log.debug("Session nicht lesbar: %s", e)
            return {"t": "media", "st": "none"}
        st = "play" if pb.playback_status == Status.PLAYING else "pause"
        if not (props.title or props.artist):
            return {"t": "media", "st": "none"}

        dur = tl.end_time - tl.start_time if tl.end_time else datetime.timedelta(0)
        pos = tl.position - tl.start_time
        if st == "play" and tl.last_updated_time:
            # Position laut Player + vergangene Zeit seit seiner letzten Meldung
            try:
                now = datetime.datetime.now(datetime.timezone.utc)
                pos += now - tl.last_updated_time
            except TypeError:
                pass
        pos_ms = max(0, int(pos.total_seconds() * 1000))
        dur_ms = max(0, int(dur.total_seconds() * 1000))
        if dur_ms and pos_ms > dur_ms:
            pos_ms = dur_ms
        return {"t": "media", "st": st, "ti": display_text(props.title, 120),
                "ar": display_text(props.artist or props.album_artist, 120),
                "al": display_text(props.album_title, 120), "app": app_name(s.source_app_user_model_id),
                "pos": pos_ms, "dur": dur_ms}

    async def cover_bytes(self):
        """Vorschaubild des aktuellen Titels. Spotify setzt es oft erst nach dem Titel - pclink.py
        fragt deshalb mehrmals nach und erkennt, wenn noch das Bild des vorigen Titels geliefert wird."""
        s = self.session
        if s is None:
            return None
        props = await s.try_get_media_properties_async()   # frisch: das Bild kann sich nach dem Titel aendern
        return await self._read_cover(props)

    async def command(self, action):
        s = self.session or (self._pick_session() if self.mgr else None)
        if s is None:
            return
        try:
            if action == "pp":
                await s.try_toggle_play_pause_async()
            elif action == "next":
                await s.try_skip_next_async()
            elif action == "prev":
                await s.try_skip_previous_async()
        except Exception as e:
            log.warning("Steuerbefehl %s fehlgeschlagen: %s", action, e)
