"""Abgleich Editor <-> Display: Layouts, Profile, Schriften (ueber die USB-Verbindung von pclink).

Regeln
- Das Display ist der gemeinsame Stand mehrerer PCs (Mac unterwegs, Windows zu Hause).
- Nie still ueberschreiben: Hat das Display eine neuere Fassung eines Layouts und wurde es hier seit dem
  letzten Abgleich ebenfalls geaendert, wird die Display-Fassung als Kopie in die Bibliothek gelegt
  ("... (vom Display)") und der Editor zeigt einen Hinweis.
- Uebertragung in Stuecken mit Pruefsumme; das Display ersetzt eine Datei erst nach vollstaendigem Empfang.
- Ohne Display wird nur lokal gespeichert; beim naechsten Verbinden wird abgeglichen.
"""
import asyncio
import base64
import json
import logging
import time
import zlib

from editor_store import EditorError, font_path, validate_layout, validate_profiles, validate_theme

log = logging.getLogger("sync")

CHUNK = 1536            # Rohbytes je Nachricht (base64 ~2 KB, Display-Zeilenpuffer 12 KB)
CHUNK_GAP_S = 0.012
ACK_TIMEOUT_S = 8.0
RETRIES = 3
DEVICE_PROFILE = "/lay/profiles.json"


def crc32(b):
    return zlib.crc32(b) & 0xFFFFFFFF


class DeviceSync:
    def __init__(self, store, link_getter, pc_name, pc_os):
        self.store = store
        self.link = link_getter          # () -> Link
        self.pc = pc_name
        self.os = pc_os                  # "mac" | "win"
        self.state = "wartet auf Display"
        self.detail = ""
        self.last_ok = 0
        self.busy = False
        self.dirty = asyncio.Event()
        self.waiters = {}                # (typ, pfad) -> Future
        self.fget_parts = {}             # pfad -> {i: bytes}
        self.ldump = None                # letzter Datenstand des Displays
        self.ldump_at = 0
        self.shot_parts = {}
        self.shot_future = None
        self.device_files = {}
        self.device_free = 0
        self.synced_version = 0
        self.progress = None             # (fertig, gesamt) waehrend einer Uebertragung

    # ---------------------------------------------------------------- Nachrichten vom Display
    def on_message(self, msg):
        t = msg.get("t")
        p = msg.get("p", "")
        if t in ("fput_ok", "fput_err", "fdel_ok", "fget_err"):
            f = self.waiters.get(("put" if t.startswith("fput") else t.split("_")[0], p))
            if f and not f.done():
                f.set_result(msg)
        elif t == "fls":
            f = self.waiters.get(("fls", ""))
            if f and not f.done():
                f.set_result(msg)
        elif t == "fget":
            parts = self.fget_parts.setdefault(p, {})
            try:
                parts[int(msg["i"])] = base64.b64decode(msg.get("d", ""))
            except (ValueError, KeyError):
                return
            if len(parts) == int(msg.get("n", 0)):
                data = b"".join(parts[i] for i in range(len(parts)))
                self.fget_parts.pop(p, None)
                f = self.waiters.get(("fget", p))
                if f and not f.done():
                    ok = crc32(data) == int(msg.get("crc", -1)) and len(data) == int(msg.get("size", -1))
                    f.set_result(data if ok else None)
        elif t == "ldump":
            self.ldump = msg
            self.ldump_at = time.time()
        elif t == "shot":
            if msg.get("err"):
                if self.shot_future and not self.shot_future.done():
                    self.shot_future.set_result(None)
                return
            self.shot_parts[int(msg.get("i", 0))] = base64.b64decode(msg.get("d", ""))
            if len(self.shot_parts) == int(msg.get("n", 0)) and self.shot_future and not self.shot_future.done():
                raw = b"".join(self.shot_parts[i] for i in range(len(self.shot_parts)))
                self.shot_future.set_result((int(msg["w"]), int(msg["h"]), raw))

    def on_connect(self):
        self.device_files = {}
        self.dirty.set()

    def kick(self):
        self.dirty.set()

    # ---------------------------------------------------------------- Bausteine
    def _connected(self):
        l = self.link()
        return l is not None and l.connected

    async def _send(self, msg):
        await asyncio.get_running_loop().run_in_executor(None, self.link().send, msg)

    async def _request(self, key, msg, timeout=ACK_TIMEOUT_S):
        fut = asyncio.get_running_loop().create_future()
        self.waiters[key] = fut
        try:
            await self._send(msg)
            return await asyncio.wait_for(fut, timeout)
        finally:
            self.waiters.pop(key, None)

    async def list_files(self):
        r = await self._request(("fls", ""), {"t": "fls"})
        if not r.get("ok"):
            raise EditorError("Display hat keinen Speicher (Firmware zu alt?)")
        self.device_free = int(r.get("free", 0))
        self.device_files = {f[0]: (int(f[1]), int(f[2])) for f in r.get("files", [])}
        return self.device_files

    async def get_file(self, path):
        data = await self._request(("fget", path), {"t": "fget", "p": path}, timeout=15)
        if isinstance(data, dict) or data is None:
            raise EditorError(f"{path} nicht lesbar")
        return data

    async def put_file(self, path, data):
        n = max(1, (len(data) + CHUNK - 1) // CHUNK)
        crc = crc32(data)
        for attempt in range(RETRIES):
            fut = asyncio.get_running_loop().create_future()
            self.waiters[("put", path)] = fut
            try:
                i = 0
                while i < n:
                    part = data[i * CHUNK:(i + 1) * CHUNK]
                    msg = {"t": "fput", "p": path, "i": i, "n": n, "d": base64.b64encode(part).decode()}
                    if i == 0:
                        msg.update({"size": len(data), "crc": crc})
                    await self._send(msg)
                    if fut.done():    # Fehler mitten drin (z.B. Stueck fehlt)
                        break
                    i += 1
                    await asyncio.sleep(CHUNK_GAP_S)
                r = await asyncio.wait_for(fut, ACK_TIMEOUT_S)
            except asyncio.TimeoutError:
                r = {"t": "fput_err", "e": "keine Antwort"}
            finally:
                self.waiters.pop(("put", path), None)
            if r.get("t") == "fput_ok":
                self.device_files[path] = (len(data), crc)
                return
            log.warning("Übertragung %s fehlgeschlagen (%s), Versuch %d", path, r.get("e"), attempt + 1)
            if r.get("e") in ("zu gross / kein Platz", "kein Speicher", "ungueltig"):
                raise EditorError(f"{path}: {r.get('e')}")
            await asyncio.sleep(0.5)
        raise EditorError(f"{path} konnte nicht übertragen werden")

    async def delete_file(self, path):
        await self._request(("fdel", path), {"t": "fdel", "p": path})
        self.device_files.pop(path, None)

    # ---------------------------------------------------------------- Abgleich
    async def sync(self):
        if self.busy or not self._connected():
            return
        self.busy = True
        try:
            self.state, self.detail = "gleicht ab", ""
            await self._sync()
            self.state, self.detail = "synchron", ""
            self.last_ok = time.time()
        except EditorError as e:
            self.state, self.detail = "Fehler", str(e)
            log.warning("Abgleich: %s", e)
        except asyncio.TimeoutError:
            self.state, self.detail = "Fehler", "Display antwortet nicht"
        except Exception as e:
            self.state, self.detail = "Fehler", str(e)[:120]
            log.exception("Abgleich")
        finally:
            self.busy = False
            self.progress = None
            if not self._connected():
                self.state = "wartet auf Display"

    async def _sync(self):
        st = self.store
        start_version = st.version
        files = await self.list_files()
        sync = st.sync_state()
        synced = sync.setdefault("layouts", {})

        # 1. Profile zusammenfuehren (je Eintrag gilt der juengere)
        local = st.profiles()
        dev = None
        if DEVICE_PROFILE in files:
            try:
                dev = validate_profiles(json.loads(await self.get_file(DEVICE_PROFILE)))
            except (ValueError, EditorError) as e:
                log.warning("Profile am Display unlesbar: %s", e)
        merged = json.loads(json.dumps(local))
        if dev:
            changed_local = False
            for k, e in dev["map"].items():
                le = merged["map"].get(k)
                if not le or e.get("at", 0) > le.get("at", 0):
                    if le and le.get("id") != e.get("id") and le.get("at", 0) > sync.get("profiles_at", 0):
                        st._notice(f"Profil „{k}“ wurde auch auf „{e.get('by') or 'einem anderen PC'}“ geändert – "
                                   "der neuere Stand gilt")
                    merged["map"][k] = e
                    changed_local = True
            for k, t in dev["tabs"].items():
                if dev.get("tabsAt", {}).get(k, 0) > merged.get("tabsAt", {}).get(k, 0):
                    merged["tabs"][k] = t
                    merged.setdefault("tabsAt", {})[k] = dev["tabsAt"][k]
                    changed_local = True
            if changed_local:
                st.save_profiles(merged, keep_meta=True)

        # 2. Layouts: alle am Display + alle, die ein Profil braucht
        needed = {e["id"] for e in merged["map"].values() if e.get("id")}
        dev_layouts = {p[5:-5] for p in files if p.startswith("/lay/L_") and p.endswith(".json")}
        for lid in sorted(needed | dev_layouts):
            path = f"/lay/{lid}.json"
            loc = st.layout(lid)
            dev_data = None
            if path in files:
                payload = st.device_payload(loc) if loc else None
                if payload is not None and files[path][1] == crc32(payload):
                    synced[lid] = loc["rev"]
                    continue   # gleich
                try:
                    dev_data = json.loads(await self.get_file(path))
                except (ValueError, EditorError) as e:
                    log.warning("Layout %s am Display unlesbar: %s", lid, e)
            if dev_data and not loc:
                self._adopt(dev_data, lid)          # vom anderen PC: in die Bibliothek
                synced[lid] = dev_data.get("rev", 0)
                continue
            if dev_data and loc:
                drev, lrev, base = dev_data.get("rev", 0), loc["rev"], synced.get(lid)
                if drev > lrev and lrev == base:
                    self._adopt(dev_data, lid)      # nur dort geaendert: uebernehmen
                    synced[lid] = drev
                    continue
                if not (lrev > drev and drev == base):
                    # beide Seiten geaendert (oder gleiche Version, anderer Inhalt): Display-Fassung als Kopie behalten
                    copy = self._adopt(dev_data, None, suffix=" (vom Display)")
                    st._notice(f"Konflikt bei „{loc['name']}“: die Fassung vom Display "
                               f"({dev_data.get('by') or 'anderer PC'}) liegt jetzt als „{copy}“ in der Bibliothek")
            if loc and lid in needed:
                await self._put_layout(loc)
                synced[lid] = loc["rev"]
        # nicht mehr benutzte Layouts am Display entfernen (sie liegen in der Bibliothek)
        for lid in dev_layouts - needed:
            await self.delete_file(f"/lay/{lid}.json")

        # 3. Schriften: was die benutzten Layouts brauchen
        want_fonts = set()
        for lid in needed:
            l = st.layout(lid)
            if l:
                want_fonts |= st.fonts_for(l)
        dev_fonts = {p[7:-4] for p in self.device_files if p.startswith("/fonts/")}
        for name in sorted(dev_fonts - want_fonts):
            await self.delete_file(f"/fonts/{name}.ttf")
        todo = []
        for name in sorted(want_fonts):
            with open(font_path(name), "rb") as f:
                data = f.read()
            cur = self.device_files.get(f"/fonts/{name}.ttf")
            if not cur or cur[1] != crc32(data):
                todo.append((name, data))
        need_bytes = sum(len(d) for _, d in todo)
        if need_bytes + 16384 > self.device_free + sum(self.device_files.get(f"/fonts/{n}.ttf", (0, 0))[0] for n, _ in todo):
            raise EditorError(f"Display-Speicher reicht nicht für die Schriften ({need_bytes // 1024} KB nötig, "
                              f"{self.device_free // 1024} KB frei) – weniger Schriftarten verwenden")
        for k, (name, data) in enumerate(todo):
            self.progress = (k, len(todo))
            self.detail = f"Schrift {name}"
            await self.put_file(f"/fonts/{name}.ttf", data)

        # 4. Profile zuletzt (die Layouts sind dann schon da)
        prof = json.dumps({"schema": 1, "map": merged["map"], "tabs": merged["tabs"], "tabsAt": merged.get("tabsAt", {})},
                          ensure_ascii=False, separators=(",", ":"), sort_keys=True).encode()
        if self.device_files.get(DEVICE_PROFILE, (0, -1))[1] != crc32(prof):
            await self.put_file(DEVICE_PROFILE, prof)
        sync["profiles_at"] = int(time.time())
        st.save_sync_state(sync)
        await self._send({"t": "lreload"})
        await self.list_files()   # freien Speicher aktualisieren
        # Aenderungen waehrend des Abgleichs? Dann gleich noch einmal
        if st.version != start_version:
            self.dirty.set()
        self.synced_version = st.version

    async def _put_layout(self, loc):
        payload = self.store.device_payload(loc)
        self.detail = f"Layout „{loc['name']}“"
        await self.put_file(f"/lay/{loc['id']}.json", payload)

    def _adopt(self, dev_data, lid, suffix=""):
        """Layout vom Display in die Bibliothek uebernehmen (samt eingebettetem Theme)."""
        st = self.store
        th = dev_data.pop("themeData", None)
        if th:
            tid = th.get("id") or ""
            cur = st.theme(tid)
            if not cur or cur["colors"] != th.get("colors"):
                try:
                    t = validate_theme({**th, "id": tid if not cur else st.new_theme_id(),
                                        "name": (th.get("name") or "Theme") + ("" if not cur else " (Display)")})
                    st.save_theme(t)
                    dev_data["theme"] = t["id"]
                except EditorError as e:
                    log.warning("Theme vom Display ungültig: %s", e)
        d = validate_layout(dev_data)
        if lid is None:
            from editor_store import new_layout_id
            d["id"] = new_layout_id()
            d["name"] = (d["name"] + suffix)[:40]
            d["rev"] = 0
            return st.save_layout(d)["name"]
        st.save_layout(d, keep_meta=True)
        log.info("Layout %s vom Display übernommen (Version %s von %s)", d["name"], d["rev"], d.get("by"))
        return d["name"]

    # ---------------------------------------------------------------- Dauerlauf
    async def task(self):
        while True:
            try:
                await asyncio.wait_for(self.dirty.wait(), 20)
            except asyncio.TimeoutError:
                pass
            self.dirty.clear()
            if not self._connected():
                self.state = "wartet auf Display"
                continue
            if self.store.version != self.synced_version or not self.device_files:
                await asyncio.sleep(0.4)   # mehrere schnelle Speichervorgaenge zusammenfassen
                await self.sync()

    async def request_dump(self):
        if self._connected():
            await self._send({"t": "ldump"})

    async def show_tab(self, tab):
        if self._connected():
            await self._send({"t": "show", "tab": tab})

    async def screenshot(self):
        if not self._connected():
            return None
        self.shot_parts = {}
        self.shot_future = asyncio.get_running_loop().create_future()
        await self._send({"t": "shot"})
        try:
            return await asyncio.wait_for(self.shot_future, 20)
        except asyncio.TimeoutError:
            return None

    def status(self):
        return {"state": self.state if self._connected() or self.state == "Fehler" else "wartet auf Display",
                "detail": self.detail, "lastOk": int(self.last_ok), "connected": self._connected(),
                "pending": self.store.version != self.synced_version, "progress": self.progress,
                "free": self.device_free, "notices": self.store.notices[-5:]}
