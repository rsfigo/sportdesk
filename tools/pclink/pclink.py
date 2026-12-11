"""SportDesk Link - Begleitprogramm fuer das SportDesk-Display (USB).

Start Windows:  pythonw tools\\pclink\\pclink.py        (ohne Fenster)
                python  tools\\pclink\\pclink.py -v     (mit Ausgabe, zum Testen)
Start Mac:      tools/pclink/start_mac.sh -v           (uv installiert die Pakete selbst)

Windows: Musik ueber die Medien-API (alle Player), GPU per NVML.
macOS:   Musik von Spotify und Apple Music (AppleScript), GPU-Last des Apple-Chips.

Laeuft im Hintergrund, verbraucht kaum Ressourcen, verbindet sich automatisch neu.
Log: tools\\pclink\\pclink.log, Geraete-Log: tools\\pclink\\device.log
"""
import asyncio
import collections
import json
import logging
import os
import secrets
import socket
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

from link import Link          # noqa: E402
from media import Media        # noqa: E402
from system import System      # noqa: E402
from claude import Claude      # noqa: E402
import claude_limits_fetch     # noqa: E402
import shortcuts               # noqa: E402
from shortcuts import Shortcuts, ShortcutError  # noqa: E402
from shortcuts_web import ShortcutApp, URL as SHORTCUT_URL  # noqa: E402
from textutil import display_text, rgb565_chunks  # noqa: E402
from editor_store import EditorStore  # noqa: E402
from device_sync import DeviceSync  # noqa: E402
from editor_web import EditorWeb  # noqa: E402

SYNC_TYPES = {"fput_ok", "fput_err", "fdel_ok", "fget", "fget_err", "fls", "ldump", "shot"}

if sys.platform == "win32":
    from notify_win import Notifications  # noqa: E402  (Discord ueber Windows-Benachrichtigungen)
else:
    Notifications = None

SINGLE_INSTANCE_PORT = 47811   # Sperre gegen Doppelstart + Empfaenger fuer Claude-Hooks (nur 127.0.0.1)
MEDIA_POLL_S = 0.5
MEDIA_FAST_POLL_S = 0.1        # nach einem Befehl vom Display
MEDIA_FAST_S = 3.0
COVER_SIZE = 136
COVER_CACHE = 40               # zuletzt gespielte Cover (je ~50 KB)
COVER_RETRY_S = 3.0            # so lange auf das richtige Cover warten (Spotify liefert es oft verspaetet)
COVER_CHUNK_GAP_S = 0.015
MEDIA_RESYNC_S = 5.0
SYS_INTERVAL_S = 2.0
HEARTBEAT_S = 2.0
NOTIFY_POLL_S = 1.0
CLAUDE_TICK_S = 1.0            # auf Aenderungen pruefen
LIMITS_REFRESH_S = 10 * 60      # Abo-Limits: hoechstens alle 10 min selbst abfragen ...
LIMITS_ACTIVE_S = 15 * 60       # ... und nur, wenn Claude in den letzten 15 min genutzt wurde
LIMITS_MAX_AGE_S = 3 * 3600     # sonst spaetestens alle 3 h (Nutzung im Browser/Handy sieht pclink nicht)
LIMITS_RETRY_S = 30 * 60        # nach einem Fehlschlag
CLAUDE_RESEND_S = 10.0         # sonst spaetestens alle 10 s (Alter, Verbrauch)
PERM_WAIT_MAX_S = 120          # Genehmigung: laengste erlaubte Wartezeit aufs Display

log = logging.getLogger("pclink")


def pc_name():
    """Name dieses PCs fuers Display (Mac: Computername aus den Systemeinstellungen)."""
    if sys.platform == "darwin":
        try:
            import subprocess
            n = subprocess.run(["scutil", "--get", "ComputerName"], capture_output=True, text=True, timeout=2).stdout.strip()
            if n:
                return display_text(n, 24)
        except Exception:
            pass
    return display_text(socket.gethostname().split(".")[0], 24)


class App:
    def __init__(self, lock=None):
        self.lock = lock
        self.claude = Claude()
        self.loop = None
        self.link = None
        self.media = Media()
        self.shortcuts = Shortcuts(media=self.media, on_media=self._media_kick)
        self.pc_name = pc_name()
        self.system = System()
        self.last_media = None
        self.last_media_sent = 0.0
        self.media_key = None         # (App, Titel, Interpret) des angezeigten Titels
        self.media_fast_until = 0.0   # nach einem Befehl schneller abfragen
        self.media_cmd_at = 0.0       # Zeitpunkt des letzten Musikbefehls (fuer die Messung im Log)
        self.covers = collections.OrderedDict()   # Cover-Cache: Titel -> (id, w, h, Stuecke)
        self.cover_job = None
        self.cover_sent = set()       # Cover-IDs, die das Geraet seit dem letzten Verbinden hat
        self.resend = asyncio.Event()
        self.perms = {}               # Anfrage-ID -> Future (True/False), nur vom Display beantwortbar
        self.perm_msgs = {}           # Anfrage-ID -> Nachricht ans Display (bei Neuverbindung erneut senden)
        self.editor = EditorStore(self.pc_name)
        self.dsync = DeviceSync(self.editor, lambda: self.link, self.pc_name, "mac" if sys.platform == "darwin" else "win")

    # ---------- Ereignisse aus dem Seriell-Thread ----------
    def on_connect(self):
        self.loop.call_soon_threadsafe(self._device_reset)

    def on_message(self, msg):
        self.loop.call_soon_threadsafe(self._handle, msg)

    def _device_reset(self):
        # Geraet (neu) verbunden: offene Genehmigungen erneut zeigen (das Display ignoriert doppelte IDs)
        if self.link and self.link.connected:
            for m in self.perm_msgs.values():
                self.link.send(m)
        self.cover_sent.clear()
        if self.link and self.link.connected:
            self.link.send({"t": "pc", "name": self.pc_name, "os": "mac" if sys.platform == "darwin" else "win"})
            self.link.send({"t": "time", "ts": int(time.time())})   # Uhr des Displays ohne WLAN
            self.link.send(self.shortcuts.display_msg())
        self.last_media = None
        self.claude_sent = None
        self.resend.set()
        self.dsync.on_connect()   # Layouts/Profile mit dem Display abgleichen

    def _handle(self, msg):
        t = msg.get("t")
        if t in SYNC_TYPES:
            self.dsync.on_message(msg)
            return
        if t == "hello":
            log.info("Geraet meldet sich (Firmware %s, letzter Neustart: %s, laeuft seit %s s)",
                     msg.get("fw"), msg.get("rr", "?"), msg.get("up", "?"))
            self._device_reset()
        elif t == "perm_ans":
            # Antwort auf eine Genehmigungsanfrage - kommt nur ueber USB vom Display
            f = self.perms.get(str(msg.get("id", "")))
            if f and not f.done():
                ok = msg.get("ok") is True
                log.info("Genehmigung %s am Display: %s", msg.get("id"), "erlaubt" if ok else "abgelehnt")
                f.set_result(ok)
        elif t == "img_need":
            # Display hat ein Cover nicht vollstaendig erhalten -> erneut senden
            img_id = msg.get("id")
            for c in self.covers.values():
                if c[0] == img_id:
                    self.cover_sent.discard(img_id)
                    log.info("Cover %s erneut gesendet", img_id)
                    asyncio.ensure_future(self.send_cover(c))
                    break
        elif t in ("sc_run", "sc_move", "sc_del", "sc_cfg"):
            asyncio.ensure_future(self._shortcut(t, msg))
        elif t == "claude_open":
            asyncio.ensure_future(self._open_claude(str(msg.get("key") or "")))
        elif t == "cmd":
            a = msg.get("a")
            log.info("Befehl vom Display: %s", a)
            asyncio.ensure_future(self._command(a))

    async def _open_claude(self, key):
        """'Claude öffnen' am Display: das Programm, in dem die Sitzung laeuft, nach vorn holen."""
        s = self.claude.sessions.get(key[3:]) if key.startswith("cl-") else None
        app = s.app if s else {}
        desktop = app.get("CLAUDE_CODE_ENTRYPOINT") == "claude-desktop" or not app
        try:
            if sys.platform == "darwin":
                # Bundle-ID des startenden Programms (Claude, Terminal, iTerm, VS Code ...); ohne Angabe: Claude-App
                bundle = app.get("__CFBundleIdentifier") or "com.anthropic.claudefordesktop"
                if not all(c.isalnum() or c in ".-_" for c in bundle):
                    return
                r = await asyncio.create_subprocess_exec("open", "-b", bundle)
                await r.wait()
                log.info("Claude öffnen: %s", bundle)
            elif sys.platform == "win32":
                if desktop:
                    names = ["claude"]
                elif app.get("TERM_PROGRAM") == "vscode":
                    names = ["code"]
                elif app.get("wt"):
                    names = ["windowsterminal"]
                else:
                    names = ["powershell", "pwsh", "cmd"]
                for n in names + ["claude"]:
                    try:
                        await shortcuts.focus_app(n)
                        log.info("Claude öffnen: %s", n)
                        return
                    except shortcuts.ShortcutError:
                        continue
        except Exception:
            log.exception("Claude öffnen")

    def send_shortcuts(self):
        if self.link and self.link.connected:
            self.link.send(self.shortcuts.display_msg())

    async def _shortcut(self, t, msg):
        sid = str(msg.get("id", ""))
        if t == "sc_cfg":
            log.info("Shortcut-App geoeffnet (vom Display)")
            import webbrowser
            webbrowser.open(SHORTCUT_URL)
            return
        if t == "sc_move":
            if self.shortcuts.move(sid, int(msg.get("d") or 0)):
                self.send_shortcuts()
            return
        if t == "sc_del":
            if self.shortcuts.delete(sid):
                log.info("Shortcut %s am Display geloescht", sid)
                self.send_shortcuts()
            return
        ok, err = True, ""
        try:
            await self.shortcuts.run(sid)
        except ShortcutError as e:
            ok, err = False, str(e)
        except Exception as e:
            log.exception("Shortcut %s", sid)
            ok, err = False, str(e)[:120]
        if not ok:
            log.warning("Shortcut %s fehlgeschlagen: %s", sid, err)
        if self.link.connected:
            self.link.send({"t": "sc_res", "id": sid, "ok": ok, "msg": err})

    async def shortcuts_task(self):
        """Liste von Hand geaendert (Datei)? -> ans Display."""
        while True:
            await asyncio.sleep(2)
            try:
                if self.shortcuts.changed_on_disk():
                    log.info("Shortcut-Liste neu geladen")
                    self.send_shortcuts()
            except Exception:
                log.exception("Shortcuts")

    def _media_kick(self):
        # Player braucht einen Moment: die naechsten 3 s im Schnelltakt abfragen statt alle 0,5 s
        self.media_fast_until = time.monotonic() + MEDIA_FAST_S
        self.media_cmd_at = time.monotonic()
        self.resend.set()

    async def _command(self, a):
        t0 = time.monotonic()
        await self.media.command(a)
        log.info("Musikbefehl %s ausgefuehrt in %.2f s", a, time.monotonic() - t0)
        self._media_kick()

    # ---------- Senden ----------
    async def send_cover(self, cover):
        """Cover in kleinen Stuecken senden: das Display liest zwischen dem Zeichnen, ein 50-KB-Block am Stueck
        laesst seinen Empfangspuffer ueberlaufen (dann fehlen Stuecke und das Cover bleibt leer)."""
        img_id, w, h, parts = cover
        if img_id in self.cover_sent or not self.link.connected:
            return
        self.cover_sent.add(img_id)
        n = len(parts)
        loop = asyncio.get_running_loop()
        for i, d in enumerate(parts):
            msg = {"t": "img", "id": img_id, "w": w, "h": h, "i": i, "n": n, "d": d}
            await loop.run_in_executor(None, self.link.send, msg)   # Schreiben blockiert nicht die Ereignisschleife
            await asyncio.sleep(COVER_CHUNK_GAP_S)

    def _cover_cached(self, key):
        c = self.covers.get(key)
        if c:
            self.covers.move_to_end(key)
        return c

    async def _load_cover(self, key, prev_id):
        """Cover fuer den Titel `key` laden. Liefert der Player noch das Bild des vorigen Titels
        (gleiche ID wie vorher), kurz weiter nachfragen - bei Titeln vom selben Album bleibt es dabei."""
        t_start = time.monotonic()
        deadline = t_start + COVER_RETRY_S
        loop = asyncio.get_running_loop()
        while True:
            cover = None
            try:
                data = await asyncio.wait_for(self.media.cover_bytes(), 5)
                if data:
                    cover = await loop.run_in_executor(None, rgb565_chunks, data, COVER_SIZE)
            except Exception as e:
                log.debug("Cover nicht lesbar: %s", e)
            if self.media_key != key:
                return                                  # Titel inzwischen gewechselt
            stale = cover is not None and cover[0] == prev_id
            if stale and time.monotonic() < deadline:
                log.debug("Cover noch vom vorigen Titel - frage erneut")
            if cover and (not stale or time.monotonic() >= deadline):
                self.covers[key] = cover
                while len(self.covers) > COVER_CACHE:
                    self.covers.popitem(last=False)
                await self.send_cover(cover)
                log.info("Cover fuer %s nach %.2f s gesendet", key[1], time.monotonic() - t_start)
                self.last_media = None                  # Zustand mit Cover-ID neu senden
                self.resend.set()
                return
            if time.monotonic() >= deadline:
                log.info("Kein Cover fuer %s", key[1])
                return
            await asyncio.sleep(0.4)

    async def media_task(self):
        while True:
            try:
                t0 = time.monotonic()
                msg = await self.media.poll()
                if msg.get("st") != "none":
                    key = (msg.get("app"), msg.get("ti"), msg.get("ar"))
                    if key != self.media_key:
                        prev = self._cover_cached(self.media_key) if self.media_key else None
                        self.media_key = key
                        if self.cover_job:
                            self.cover_job.cancel()
                        self.cover_job = None
                        if not self._cover_cached(key):
                            self.cover_job = asyncio.ensure_future(self._load_cover(key, prev[0] if prev else 0))
                    cover = self._cover_cached(key)
                    msg["cv"] = cover[0] if cover else 0   # 0 = Platzhalter, nie das Cover des vorigen Titels
                    if cover and self.link.connected and cover[0] not in self.cover_sent:
                        asyncio.ensure_future(self.send_cover(cover))
                else:
                    self.media_key = None
                if self.link.connected:
                    key = {k: v for k, v in msg.items() if k != "pos"}
                    now = time.monotonic()
                    resync = msg.get("st") == "play" and now - self.last_media_sent > MEDIA_RESYNC_S
                    if key != self.last_media or resync:
                        self.link.send(msg)
                        if self.media_cmd_at and (key.get("ti") != (self.last_media or {}).get("ti")
                                                  or key.get("st") != (self.last_media or {}).get("st")):
                            log.info("Neuer Zustand %.2f s nach dem Befehl gesendet (%s, %s)", now - self.media_cmd_at,
                                     key.get("st"), key.get("ti"))
                            self.media_cmd_at = 0
                        self.last_media = key
                        self.last_media_sent = now
                log.debug("Musik abgefragt in %.0f ms", (time.monotonic() - t0) * 1000)
            except Exception:
                log.exception("Musik")
                await asyncio.sleep(2)
            wait = MEDIA_FAST_POLL_S if time.monotonic() < self.media_fast_until else MEDIA_POLL_S
            try:
                await asyncio.wait_for(self.resend.wait(), wait)
            except asyncio.TimeoutError:
                pass
            self.resend.clear()

    def _media_changed(self):
        """Windows-Ereignis (anderer Thread): Player hat etwas geaendert."""
        if self.loop:
            self.loop.call_soon_threadsafe(self.resend.set)

    async def sys_task(self):
        while True:
            if self.link.connected:
                try:
                    self.link.send(self.system.snapshot())
                except Exception:
                    log.exception("System")
            await asyncio.sleep(SYS_INTERVAL_S)

    async def claude_task(self):
        self.claude_sent, sent_at = None, 0.0
        while True:
            if self.link.connected:
                try:
                    msg = self.claude.snapshot()   # im Event-Loop: Hooks aendern dieselben Daten
                    now = time.monotonic()
                    if msg != self.claude_sent or now - sent_at > CLAUDE_RESEND_S:
                        self.link.send(msg)
                        self.claude_sent, sent_at = msg, now
                except Exception:
                    log.exception("Claude")
            await asyncio.sleep(CLAUDE_TICK_S)

    async def limits_task(self):
        """Abo-Limits aktuell halten, auch ohne Claude im Terminal (claude_limits_fetch).

        Abfrage nur, wenn der Stand aelter als LIMITS_REFRESH_S ist und Claude in den letzten
        LIMITS_ACTIVE_S genutzt wurde (sonst aendert sich nichts), oder wenn ein Fenster abgelaufen ist
        und Claude seither genutzt wurde. Nach einem Fehlschlag LIMITS_RETRY_S Pause."""
        await asyncio.sleep(20)
        next_try = 0.0
        while True:
            try:
                now = time.time()
                age = self.claude.limits_age()
                active = self.claude.last_activity()
                stale = age is None or age >= LIMITS_REFRESH_S
                used_since = age is None or active > now - age
                want = (stale and (active > now - LIMITS_ACTIVE_S or (age is not None and age > LIMITS_MAX_AGE_S))
                        or (self.claude.limits_expired() and used_since))
                if want and now >= next_try and claude_limits_fetch.enabled():
                    rl = await self.loop.run_in_executor(None, claude_limits_fetch.fetch)
                    if rl:
                        self.claude.set_limits(rl)
                        log.info("Limits selbst abgefragt: %s", ", ".join(
                            "%s %s %%" % (k, v["used_percentage"]) for k, v in rl.items()))
                        if self.link.connected:
                            msg = self.claude.snapshot()
                            self.link.send(msg)
                            self.claude_sent = msg
                        next_try = 0.0
                    else:
                        next_try = time.time() + LIMITS_RETRY_S
            except Exception:
                log.exception("Limits")
            await asyncio.sleep(60)

    async def _hook_client(self, reader, writer):
        """Eine Zeile JSON von claude_hook.py (Claude-Code-Hook) entgegennehmen."""
        try:
            line = await asyncio.wait_for(reader.readline(), 2)
            ev = json.loads(line or b"{}")
            if isinstance(ev, dict) and ev.get("hook_event_name") == "PermissionRequest" and ev.get("wait"):
                answer = await self._permission(ev)
                writer.write(json.dumps({"decision": answer}).encode() + b"\n")
                await writer.drain()
            elif isinstance(ev, dict) and ev.get("t") == "ntf":
                # Test-Meldung (notify_test.py) direkt weiterreichen
                if self.link.connected:
                    self.link.send(ev)
            elif isinstance(ev, dict):
                if ev.get("hook_event_name") == "StatusLine":
                    self.claude.on_statusline(ev)   # Abo-Limits aus der Claude-Code-Statuszeile
                else:
                    self.claude.on_hook(ev)
                ntf = self.claude.take_notifications()
                if self.link.connected:   # Statuswechsel sofort zeigen
                    msg = self.claude.snapshot()
                    self.link.send(msg)
                    self.claude_sent = msg
                    for n in ntf:
                        self.link.send(n)
        except (asyncio.TimeoutError, ValueError):
            pass
        except Exception:
            log.exception("Hook")
        finally:
            writer.close()

    async def _permission(self, ev):
        """Genehmigung aufs Display bringen und auf die Antwort warten.
        -> "allow" / "deny" / None (keine Antwort: Claude Code zeigt den normalen Dialog am PC)."""
        if not self.link.connected:
            return None
        wait = min(float(ev.get("wait") or 30), PERM_WAIT_MAX_S)
        pid = secrets.token_hex(8)                       # bindet die Antwort an genau diese Anfrage
        tool = ev.get("tool_name", "")
        ti = ev.get("tool_input") or {}
        what = ti.get("command") or ti.get("file_path") or ti.get("url") or ti.get("pattern") or ti.get("description") or ""
        sess = self.claude.sessions.get(ev.get("session_id", ""))
        name = (sess.title if sess and sess.title else os.path.basename((ev.get("cwd") or "").rstrip("/\\")))
        fut = self.loop.create_future()
        self.perms[pid] = fut
        self.claude.on_hook({**ev, "hook_event_name": "Notification", "notification_type": "permission_prompt",
                             "message": f"Genehmigung: {tool}"})
        self.claude.take_notifications()   # die Anfrage selbst ist die Meldung - kein extra "wartet"-Hinweis
        msg = {"t": "perm", "id": pid, "tool": display_text(tool, 40), "tx": display_text(what, 400),
               "desc": display_text(ti.get("description", ""), 120) if ti.get("command") else "",
               "sub": display_text(name, 60), "to": int(wait)}
        self.perm_msgs[pid] = msg
        self.link.send(msg)
        log.info("Genehmigung %s angefragt: %s", pid, tool)
        try:
            ok = await asyncio.wait_for(fut, wait)
        except asyncio.TimeoutError:
            ok = None
            log.info("Genehmigung %s: keine Antwort - Dialog am PC", pid)
        finally:
            self.perms.pop(pid, None)
            self.perm_msgs.pop(pid, None)
            if self.link.connected:
                self.link.send({"t": "perm_end", "id": pid})
        if ok is None:
            return None
        # in beiden Faellen arbeitet Claude weiter (bei "deny" mit dem Hinweis, dass abgelehnt wurde)
        self.claude.on_hook({**ev, "hook_event_name": "PostToolUse"})
        self.claude.take_notifications()
        return "allow" if ok else "deny"

    async def notify_task(self):
        """Discord (nur Windows): neue Benachrichtigungen ans Display."""
        notes = Notifications()
        await notes.init()
        while not notes.disabled:
            try:
                for msg in await notes.poll():
                    if self.link.connected:
                        self.link.send(msg)
            except Exception:
                log.exception("Benachrichtigungen")
                await asyncio.sleep(10)
            await asyncio.sleep(NOTIFY_POLL_S)

    async def heartbeat_task(self):
        n = 0
        while True:
            if self.link.connected:
                self.link.send({"t": "hb"})
                n += 1
                if n % 300 == 0:   # alle 10 min Uhrzeit nachstellen (Display ohne WLAN/NTP)
                    self.link.send({"t": "time", "ts": int(time.time())})
            await asyncio.sleep(HEARTBEAT_S)

    async def main(self):
        self.loop = asyncio.get_running_loop()
        self.media.on_change = self._media_changed
        self.link = Link(self.on_message, self.on_connect)
        await self.media.init()
        hb = asyncio.ensure_future(self.heartbeat_task())   # sofort: das Display soll nie "nur Strom" annehmen
        # Erster Durchlauf ueber alle Claude-Protokolle dauert ein paar Sekunden: im Thread und bevor Hooks
        # und Sende-Tasks laufen (sonst bleiben Herzschlaege aus und das Display meldet "PC getrennt")
        t0 = time.monotonic()
        await self.loop.run_in_executor(None, self.claude.snapshot)
        log.info("Claude-Protokolle gelesen (%.1f s)", time.monotonic() - t0)
        if self.lock is not None:
            await asyncio.start_server(self._hook_client, sock=self.lock)
        log.info("SportDesk Link laeuft")
        await ShortcutApp(self.shortcuts, self.send_shortcuts, self.pc_name,
                          extra=EditorWeb(self.editor, self.dsync, self)).start()
        tasks = [hb, self.media_task(), self.sys_task(), self.claude_task(), self.shortcuts_task(), self.dsync.task(),
                 self.limits_task()]
        if Notifications is not None:
            tasks.append(self.notify_task())
        await asyncio.gather(*tasks)


def single_instance():
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        s.bind(("127.0.0.1", SINGLE_INSTANCE_PORT))
        s.listen(16)
    except OSError:
        return None
    return s


def main():
    verbose = "-v" in sys.argv
    handlers = [logging.FileHandler(os.path.join(HERE, "pclink.log"), encoding="utf-8")]
    if verbose and sys.stdout:
        handlers.append(logging.StreamHandler(sys.stdout))
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(name)s: %(message)s", handlers=handlers)
    lock = single_instance()
    if lock is None:
        log.info("SportDesk Link laeuft bereits")
        return
    try:
        asyncio.run(App(lock).main())
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
