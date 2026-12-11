"""Abgleich zweier PCs ueber ein (simuliertes) Display: python3 test_editor_sync.py"""
import asyncio, base64, json, sys, zlib
import os, tempfile
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
TMP = tempfile.mkdtemp()
import editor_store as E, device_sync as D
D.CHUNK_GAP_S = 0
class FakeDevice:
    """Speicher wie am Display (fls/fget/fput/fdel)."""
    def __init__(s): s.files = {}; s.up = {}; s.sync = None; s.connected = True
    def send(s, m):
        t = m["t"]; r = []
        if t == "fls": r.append({"t": "fls", "ok": True, "free": 900000, "files": [[p, len(d), zlib.crc32(d) & 0xffffffff] for p, d in s.files.items()]})
        elif t == "fget":
            d = s.files[m["p"]]; r.append({"t": "fget", "p": m["p"], "i": 0, "n": 1, "size": len(d), "crc": zlib.crc32(d) & 0xffffffff, "d": base64.b64encode(d).decode()})
        elif t == "fput":
            u = s.up.setdefault(m["p"], []); u.append(base64.b64decode(m["d"]))
            if len(u) == m["n"]: s.files[m["p"]] = b"".join(u); del s.up[m["p"]]; r.append({"t": "fput_ok", "p": m["p"]})
        elif t == "fdel": s.files.pop(m["p"], None); r.append({"t": "fdel_ok", "p": m["p"]})
        for x in r: s.loop.call_soon_threadsafe(s.sync.on_message, x)
async def main():
    dev = FakeDevice(); dev.loop = asyncio.get_running_loop()
    mac = E.EditorStore("Mac", base=os.path.join(TMP, "mac")); win = E.EditorStore("Windows", base=os.path.join(TMP, "win"))
    smac = D.DeviceSync(mac, lambda: dev, "Mac", "mac"); swin = D.DeviceSync(win, lambda: dev, "Windows", "win")
    async def run(s): dev.sync = s; await s.sync(); return s.state, s.detail
    L = mac.layouts()[0]; lid = L["id"]
    p = mac.profiles(); p["map"]["pc"] = {"id": lid}; mac.save_profiles(p)
    print("1 Mac -> Display:", await run(smac), sorted(dev.files)[:3], "...")
    print("2 Windows holt:", await run(swin), "Layout da:", bool(win.layout(lid)), "Profil:", win.profiles()["map"].get("pc", {}).get("id") == lid)
    w = win.layout(lid); w["name"] = "Von Windows"; win.save_layout(w)
    print("3 Windows aendert + sync:", await run(swin))
    print("4 Mac holt (Mac unveraendert):", await run(smac), "Name:", mac.layout(lid)["name"])
    m = mac.layout(lid); m["name"] = "Mac-Fassung"; mac.save_layout(m)
    w = win.layout(lid); w["name"] = "Windows-Fassung"; win.save_layout(w)
    await run(swin)
    print("5 Konflikt, Mac sync:", await run(smac))
    print("  Mac-Bibliothek:", sorted(l["name"] for l in mac.layouts() if "Fassung" in l["name"]))
    print("  Hinweis:", mac.notices[-1]["text"] if mac.notices else None)
    dev.connected = False; m = mac.layout(lid); m["name"] = "offline"; mac.save_layout(m)
    await smac.sync(); print("6 ohne Display: Status", smac.status()["state"], "pending", smac.status()["pending"])
asyncio.run(main())
