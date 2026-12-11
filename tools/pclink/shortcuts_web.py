"""Shortcut-App: kleine Weboberflaeche auf http://127.0.0.1:47812 (nur dieser PC).

Laeuft in pclink mit. Oeffnen: Display > Shortcuts > "Am PC bearbeiten", oder
    python tools/pclink/shortcuts_app.py

Schutz: lauscht nur auf 127.0.0.1, prueft den Host-Kopf (gegen DNS-Rebinding) und verlangt fuer jede
Aenderung den Kopf "X-SportDesk: 1" - den kann eine fremde Webseite im Browser nicht mitschicken.
"""
import asyncio
import glob
import json
import logging
import os
import sys

from shortcuts import (ACTION_TYPES, ICONS, MEDIA_ACTIONS, MODIFIERS, NAMED_KEYS, SYSTEM_ACTIONS,
                       ShortcutError, validate_config)

log = logging.getLogger("shortcut-app")
PORT = 47812
URL = f"http://127.0.0.1:{PORT}/"
HERE = os.path.dirname(os.path.abspath(__file__))
FA_FONT = os.path.join(HERE, "..", "fonts", "FontAwesome5.woff")
FA_FONT_COPY = os.path.join(HERE, "FontAwesome5.woff")   # Autostart-Kopie am Mac (ohne tools/fonts)
ALLOWED_HOSTS = {f"127.0.0.1:{PORT}", f"localhost:{PORT}"}


def installed_apps():
    """Programme fuer die Auswahlliste: Mac /Applications, Windows Startmenue-Verknuepfungen."""
    apps = []
    if sys.platform == "darwin":
        for d in ("/Applications", "/System/Applications", os.path.expanduser("~/Applications")):
            for p in glob.glob(os.path.join(d, "*.app")) + glob.glob(os.path.join(d, "*", "*.app")):
                apps.append({"name": os.path.basename(p)[:-4], "app": os.path.basename(p)[:-4]})
    elif sys.platform == "win32":
        roots = [os.path.join(os.environ.get("APPDATA", ""), r"Microsoft\Windows\Start Menu\Programs"),
                 os.path.join(os.environ.get("PROGRAMDATA", ""), r"Microsoft\Windows\Start Menu\Programs")]
        for r in roots:
            for p in glob.glob(os.path.join(r, "**", "*.lnk"), recursive=True):
                n = os.path.basename(p)[:-4]
                if "uninstall" in n.lower() or "deinstall" in n.lower():
                    continue
                apps.append({"name": n, "app": p})
    seen, out = set(), []
    for a in sorted(apps, key=lambda a: a["name"].lower()):
        if a["name"].lower() not in seen:
            seen.add(a["name"].lower())
            out.append(a)
    return out


class ShortcutApp:
    def __init__(self, shortcuts, on_saved, pc_name, extra=None):
        self.extra = extra             # weitere Seiten (Editor), gleicher Schutz
        self.sc = shortcuts
        self.on_saved = on_saved       # () -> None: Liste ans Display schicken
        self.pc_name = pc_name

    async def start(self):
        try:
            await asyncio.start_server(self._client, "127.0.0.1", PORT)
            log.info("Shortcut-App: %s", URL)
        except OSError as e:
            log.warning("Shortcut-App nicht gestartet (Port %d belegt?): %s", PORT, e)

    async def _client(self, reader, writer):
        try:
            head = await asyncio.wait_for(reader.readuntil(b"\r\n\r\n"), 10)
            lines = head.decode("latin-1").split("\r\n")
            method, path, _ = (lines[0].split(" ") + ["", ""])[:3]
            hdr = {}
            for ln in lines[1:]:
                if ":" in ln:
                    k, v = ln.split(":", 1)
                    hdr[k.strip().lower()] = v.strip()
            body = b""
            n = int(hdr.get("content-length", "0") or 0)
            if n > 4 * 1024 * 1024:
                return await self._send(writer, 413, {"error": "zu gross"})
            if n:
                body = await asyncio.wait_for(reader.readexactly(n), 10)
            if hdr.get("host") not in ALLOWED_HOSTS:
                return await self._send(writer, 403, {"error": "Host"})
            if "?" in path:
                hdr[":query"] = path.split("?", 1)[1]
            await self._route(writer, method, path.split("?")[0], hdr, body)
        except (asyncio.IncompleteReadError, asyncio.TimeoutError, ConnectionError, asyncio.LimitOverrunError):
            pass
        except Exception:
            log.exception("Shortcut-App")
        finally:
            try:
                writer.close()
            except Exception:
                pass

    async def _send(self, writer, code, data, ctype="application/json; charset=utf-8", strict=False):
        if not isinstance(data, (bytes, bytearray)):
            data = json.dumps(data, ensure_ascii=False).encode("utf-8")
        status = {200: "OK", 400: "Bad Request", 403: "Forbidden", 404: "Not Found", 413: "Too Large"}.get(code, "OK")
        csp = ("Content-Security-Policy: default-src 'self'; script-src 'self' 'wasm-unsafe-eval'; "
               "style-src 'self' 'unsafe-inline'; img-src 'self' data: blob:; font-src 'self' data:; "
               "connect-src 'self'; frame-ancestors 'none'\r\n") if strict and ctype.startswith("text/html") else ""
        head = (f"HTTP/1.1 {code} {status}\r\nContent-Type: {ctype}\r\nContent-Length: {len(data)}\r\n"
                "Cache-Control: no-store\r\nX-Frame-Options: DENY\r\nX-Content-Type-Options: nosniff\r\n" + csp +
                "Connection: close\r\n\r\n")
        writer.write(head.encode() + data)
        await writer.drain()

    async def _route(self, w, method, path, hdr, body):
        if method == "POST":
            origin = hdr.get("origin")
            if origin and origin.replace("http://", "") not in ALLOWED_HOSTS:
                return await self._send(w, 403, {"error": "Origin"})
        if self.extra:
            async def send(code, data, ctype="application/json; charset=utf-8"):
                await self._send(w, code, data, ctype, strict=path.startswith("/editor"))
            if await self.extra.handle(send, method, path, hdr, body):
                return
        if method == "GET" and path == "/":
            with open(os.path.join(HERE, "shortcuts_app.html"), "rb") as f:
                return await self._send(w, 200, f.read(), "text/html; charset=utf-8")
        if method == "GET" and path == "/fa.woff":
            for p in (FA_FONT, FA_FONT_COPY):
                if os.path.exists(p):
                    with open(p, "rb") as f:
                        return await self._send(w, 200, f.read(), "font/woff")
            return await self._send(w, 404, {"error": "Schrift fehlt"})
        if method == "GET" and path == "/api/meta":
            return await self._send(w, 200, {
                "pc": self.pc_name, "os": sys.platform, "icons": ICONS, "types": ACTION_TYPES,
                "media": MEDIA_ACTIONS, "system": SYSTEM_ACTIONS, "modifiers": MODIFIERS, "keys": NAMED_KEYS})
        if method == "GET" and path == "/api/config":
            self.sc.changed_on_disk()
            return await self._send(w, 200, self.sc.cfg)
        if method == "GET" and path == "/api/apps":
            apps = await asyncio.get_running_loop().run_in_executor(None, installed_apps)
            return await self._send(w, 200, apps)
        if method == "POST":
            # Aenderungen nur von der eigenen Seite (fremde Seiten koennen den Kopf nicht setzen)
            if hdr.get("x-sportdesk") != "1" or "application/json" not in hdr.get("content-type", ""):
                return await self._send(w, 403, {"error": "nicht erlaubt"})
            origin = hdr.get("origin")
            if origin and origin.replace("http://", "") not in ALLOWED_HOSTS:
                return await self._send(w, 403, {"error": "Origin"})
            try:
                data = json.loads(body or b"{}")
            except ValueError:
                return await self._send(w, 400, {"error": "Ungültige Daten"})
            if path == "/api/config":
                try:
                    cfg = self.sc.save(validate_config(data))
                except ShortcutError as e:
                    return await self._send(w, 400, {"error": str(e)})
                self.on_saved()
                return await self._send(w, 200, cfg)
            if path == "/api/test":
                try:
                    await self.sc.run(action=data.get("action"))
                except ShortcutError as e:
                    return await self._send(w, 400, {"error": str(e)})
                except Exception as e:
                    return await self._send(w, 400, {"error": f"Fehler: {e}"})
                return await self._send(w, 200, {"ok": True})
        return await self._send(w, 404, {"error": "unbekannt"})
