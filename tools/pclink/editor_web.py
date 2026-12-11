"""SportDesk-Editor: HTTP-Schnittstelle unter http://127.0.0.1:47812/editor/ (gleicher Server wie die Shortcut-App,
gleicher Schutz: nur 127.0.0.1, Host-Pruefung, Aenderungen nur mit Kopf X-SportDesk und passendem Origin)."""
import asyncio
import base64
import json
import logging
import os
import struct
import sys
import time
import zlib

from editor_store import (TABS, EditorError, font_families, font_path, new_layout_id, template_layouts,
                          validate_layout)

log = logging.getLogger("editor")
HERE = os.path.dirname(os.path.abspath(__file__))
EDITOR_DIRS = [os.path.join(HERE, "..", "editor"), os.path.join(HERE, "editor")]
TYPES = {".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8", ".css": "text/css; charset=utf-8",
         ".wasm": "application/wasm", ".ttf": "font/ttf", ".woff": "font/woff", ".json": "application/json",
         ".svg": "image/svg+xml", ".png": "image/png"}


def editor_dir():
    for d in EDITOR_DIRS:
        if os.path.isfile(os.path.join(d, "index.html")):
            return os.path.abspath(d)
    return None


def png(w, h, rgb565_le):
    """RGB565 (little endian, wie LVGL im Speicher) -> PNG ohne Zusatzpakete."""
    rows = bytearray()
    for y in range(h):
        rows.append(0)
        off = y * w * 2
        for x in range(w):
            v = rgb565_le[off + 2 * x] | (rgb565_le[off + 2 * x + 1] << 8)
            r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
            rows += bytes(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(bytes(rows), 6)) + chunk(b"IEND", b""))


class EditorWeb:
    def __init__(self, store, sync, app):
        self.store = store
        self.sync = sync
        self.app = app          # pclink App (Cover, Shortcuts, PC-Name)
        self.dump_asked = 0.0

    async def handle(self, send, method, path, hdr, body):
        """True = bearbeitet. send(code, data, ctype=...)"""
        if path in ("/editor", "/editor/"):
            path = "/editor/index.html"
        if method == "GET" and path.startswith("/editor/"):
            return await self._static(send, path[len("/editor/"):])
        if not path.startswith("/api/ed/"):
            return False
        try:
            if method == "GET":
                return await self._get(send, path[8:], hdr)
            if method == "POST":
                if hdr.get("x-sportdesk") != "1" or "application/json" not in hdr.get("content-type", ""):
                    await send(403, {"error": "nicht erlaubt"})
                    return True
                try:
                    data = json.loads(body or b"{}")
                except ValueError:
                    await send(400, {"error": "Ungültige Daten"})
                    return True
                return await self._post(send, path[8:], data)
        except EditorError as e:
            await send(400, {"error": str(e)})
            return True
        await send(404, {"error": "unbekannt"})
        return True

    async def _static(self, send, rel):
        d = editor_dir()
        ext = os.path.splitext(rel)[1]
        if not d or ".." in rel or rel.startswith("/") or ext not in TYPES:
            await send(404, {"error": "nicht gefunden"})
            return True
        p = os.path.abspath(os.path.join(d, rel))
        if not p.startswith(d + os.sep) or not os.path.isfile(p):
            await send(404, {"error": "nicht gefunden"})
            return True
        with open(p, "rb") as f:
            await send(200, f.read(), TYPES[ext])
        return True

    # ---------------------------------------------------------------- Lesen
    async def _get(self, send, p, hdr):
        st = self.store
        if p == "state":
            icons = []
            d = editor_dir()
            try:
                with open(os.path.join(d, "fonts", "icons.json")) as f:
                    icons = json.load(f)
            except (OSError, TypeError, ValueError):
                pass
            await send(200, {
                "pc": self.app.pc_name, "os": "mac" if sys.platform == "darwin" else "win",
                "fonts": font_families(), "icons": icons, "tabs": TABS,
                "themes": st.themes(), "layouts": [self._summary(l) for l in st.layouts()],
                "profiles": st.profiles(), "palettes": st.palettes(), "sync": self.sync.status(),
                "shortcuts": [{"id": s.get("id"), "name": s.get("name"), "icon": s.get("icon"), "color": s.get("color")}
                              for s in self.app.shortcuts.cfg.get("shortcuts", [])],
                "templates": [{"name": l["name"], "theme": l["theme"], "n": len(l["widgets"])} for l in template_layouts("")],
            })
            return True
        if p.startswith("layout/"):
            l = st.layout(p[7:])
            await send(200 if l else 404, l or {"error": "nicht gefunden"})
            return True
        if p == "sync":
            await send(200, self.sync.status())
            return True
        if p == "data":
            # Daten wie am Display (gleiche Werte fuer die Vorschau); hoechstens jede Sekunde neu anfordern
            now = time.time()
            if now - self.dump_asked > 0.9:
                self.dump_asked = now
                await self.sync.request_dump()
            dump = self.sync.ldump if self.sync.ldump and now - self.sync.ldump_at < 10 else None
            await send(200, {"connected": self.sync.status()["connected"], "dump": dump,
                             "age": round(now - self.sync.ldump_at, 1) if dump else None})
            return True
        if p.startswith("image/"):
            try:
                img_id = int(p[6:])
            except ValueError:
                img_id = -1
            for c in self.app.covers.values():
                if c[0] == img_id:
                    raw = b"".join(base64.b64decode(x) for x in c[3])
                    await send(200, struct.pack("<HH", c[1], c[2]) + raw, "application/octet-stream")
                    return True
            await send(404, {"error": "Bild fehlt"})
            return True
        if p == "shot":
            q = dict(x.split("=", 1) for x in hdr.get(":query", "").split("&") if "=" in x)
            tab = "home" if q.get("home") == "1" else q.get("tab", "")
            if tab in TABS:
                await self.sync.show_tab(tab)        # z.B. zum Vergleich die bearbeitete Seite zeigen
                await asyncio.sleep(1.2)
            r = await self.sync.screenshot()
            if not r:
                await send(404, {"error": "Display nicht verbunden oder antwortet nicht"})
                return True
            w, h, raw = r
            data = await asyncio.get_running_loop().run_in_executor(None, png, w, h, raw)
            await send(200, data, "image/png")
            return True
        if p.startswith("font/") and p.endswith(".ttf"):
            fp = font_path(p[5:-4])
            if not fp:
                await send(404, {"error": "Schrift fehlt"})
                return True
            with open(fp, "rb") as f:
                await send(200, f.read(), "font/ttf")
            return True
        if p.startswith("export"):
            q = hdr.get(":query", "")
            ids = [x for x in q.replace("ids=", "").split(",") if x] or None
            await send(200, st.export_bundle(ids), "application/json; charset=utf-8")
            return True
        await send(404, {"error": "unbekannt"})
        return True

    @staticmethod
    def _summary(l):
        return {"id": l["id"], "name": l["name"], "rev": l["rev"], "updated": l["updated"], "by": l.get("by", ""),
                "theme": l["theme"], "area": l["area"], "n": len(l["widgets"])}

    # ---------------------------------------------------------------- Aendern
    async def _post(self, send, p, d):
        st = self.store
        res = None
        if p == "layout":
            res = st.save_layout(d.get("layout"), expect_rev=d.get("expectRev"))
        elif p == "layout/new":
            tpl = d.get("template")
            name = str(d.get("name") or "Neues Layout")[:40]
            if tpl:
                src = next((l for l in template_layouts(self.app.pc_name) if l["name"] == tpl), None)
                if not src:
                    raise EditorError("Vorlage nicht gefunden")
                src["name"], src["rev"] = name, 0
                res = st.save_layout(src)
            else:
                res = st.save_layout({"schema": 1, "id": new_layout_id(), "name": name, "rev": 0,
                                      "theme": d.get("theme") or "T_nacht", "area": d.get("area") or "content",
                                      "widgets": []})
        elif p.startswith("layout/") and p.endswith("/duplicate"):
            res = st.duplicate_layout(p[7:-10], d.get("name"))
        elif p.startswith("layout/") and p.endswith("/delete"):
            st.delete_layout(p[7:-7])
            res = {"ok": True}
        elif p == "theme":
            t = d.get("theme") or {}
            if not t.get("id"):
                t["id"] = st.new_theme_id()
            res = st.save_theme(t)
        elif p.startswith("theme/") and p.endswith("/delete"):
            st.delete_theme(p[6:-7])
            res = {"ok": True}
        elif p.startswith("theme/") and p.endswith("/duplicate"):
            src = st.theme(p[6:-10])
            if not src:
                raise EditorError("Theme nicht gefunden")
            res = st.save_theme({**src, "id": st.new_theme_id(), "name": (src["name"] + " (Kopie)")[:30], "rev": 0})
        elif p == "profiles":
            res = st.save_profiles(d.get("profiles"))
        elif p == "palettes":
            res = st.save_palettes(d.get("colors"))
        elif p == "import":
            res = st.import_bundle(d.get("bundle"))
        elif p == "validate":
            res = validate_layout(d.get("layout"))
        elif p == "sync":
            self.sync.kick()
            res = self.sync.status()
        else:
            await send(404, {"error": "unbekannt"})
            return True
        if p not in ("validate", "sync", "palettes"):
            self.sync.kick()
        await send(200, res)
        return True
