"""Claude-Code-Hooks fuer das SportDesk-Display ein- oder austragen (~/.claude/settings.json).

    python3 claude_setup.py                       Status-Hooks eintragen   (Windows: python claude_setup.py)
    python3 claude_setup.py --approvals           zusaetzlich: Genehmigungen auf dem Display (30 s)
    python3 claude_setup.py --approvals --wait 45 ... mit anderer Wartezeit (5-120 s)
    python3 claude_setup.py --statusline          nur: Abo-Limits (5 h / 7 Tage) ueber die Statuszeile
    python3 claude_setup.py --remove              alles wieder entfernen (auch die Statuszeile)

Statuszeile: Claude Code gibt der Statuszeile bei Pro/Max-Abos die offiziellen Limits (rate_limits) mit.
claude_statusline.py reicht nur diese an SportDesk Link weiter. Eine schon vorhandene eigene Statuszeile
bleibt erhalten: sie wird weiter aufgerufen und angezeigt.

Genehmigungen: fragt Claude Code um Erlaubnis, erscheint die Anfrage zuerst auf dem Display (Erlauben /
Ablehnen). Kommt dort keine Antwort, ist das Display nicht verbunden oder laeuft SportDesk Link nicht,
fragt Claude Code ganz normal am PC - in der Wartezeit ist der Dialog am PC noch nicht zu sehen.

Die Hooks melden nur, was Claude Code gerade tut (Session, Werkzeug, Status) an SportDesk Link auf
127.0.0.1. Sie geben nichts zurueck und koennen Claude nicht beeinflussen. Vor jeder Aenderung wird
eine Sicherung settings.json.bak-sportdesk angelegt. Andere Hooks bleiben unveraendert.
"""
import json
import os
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
HOOK = os.path.join(HERE, "claude_hook.py")
SETTINGS = os.path.join(os.path.expanduser("~"), ".claude", "settings.json")
MARK = "claude_hook.py"
STATUSLINE = os.path.join(HERE, "claude_statusline.py")
SL_MARK = "claude_statusline.py"
EVENTS = ["SessionStart", "UserPromptSubmit", "PreToolUse", "PostToolUse", "Notification",
          "Stop", "StopFailure", "SubagentStop", "SessionEnd"]
TOOL_EVENTS = ("PreToolUse", "PostToolUse")


def python_cmd():
    if sys.platform == "win32":
        return f'"{sys.executable}"'
    return "/usr/bin/python3"     # Mac: System-Python, der Hook braucht nur die Standardbibliothek


def strip(hooks):
    """Unsere Eintraege entfernen, alles andere behalten."""
    for ev in list(hooks):
        groups = []
        for g in hooks[ev]:
            hs = [h for h in g.get("hooks", []) if MARK not in h.get("command", "")]
            if hs:
                groups.append({**g, "hooks": hs})
        if groups:
            hooks[ev] = groups
        else:
            del hooks[ev]


def _quote(s):
    return '"' + s.replace('"', '\\"') + '"'


ORIG_FILE = os.path.join(os.path.expanduser("~"), ".sportdesk", "statusline_original.json")


def set_statusline(data, remove):
    """statusLine eintragen (eine vorhandene wird per --chain weiter aufgerufen und in ORIG_FILE gemerkt)
    bzw. beim Entfernen das Original zuruecklegen. settings.json bekommt keine fremden Schluessel."""
    sl = data.get("statusLine")
    if isinstance(sl, dict) and SL_MARK in sl.get("command", ""):
        try:   # Ausgangszustand herstellen
            with open(ORIG_FILE, encoding="utf-8") as f:
                data["statusLine"] = json.load(f)
        except (OSError, ValueError):
            data.pop("statusLine", None)
        sl = data.get("statusLine")
    if remove:
        try:
            os.remove(ORIG_FILE)
        except OSError:
            pass
        return
    cmd = f'{python_cmd()} {_quote(STATUSLINE)}'
    new = {"type": "command", "command": cmd}
    if isinstance(sl, dict) and sl.get("command"):
        new["command"] = f'{cmd} --chain {_quote(sl["command"])}'
        for k in ("padding", "refreshInterval"):
            if k in sl:
                new[k] = sl[k]
        os.makedirs(os.path.dirname(ORIG_FILE), exist_ok=True)
        with open(ORIG_FILE, "w", encoding="utf-8") as f:
            json.dump(sl, f)
    else:
        try:
            os.remove(ORIG_FILE)
        except OSError:
            pass
    data["statusLine"] = new


def main():
    remove = "--remove" in sys.argv
    if "--statusline" in sys.argv:
        data = {}
        if os.path.exists(SETTINGS):
            with open(SETTINGS, encoding="utf-8") as f:
                data = json.load(f)
            shutil.copy2(SETTINGS, SETTINGS + ".bak-sportdesk")
        set_statusline(data, False)
        with open(SETTINGS, "w", encoding="utf-8") as f:
            json.dump(data, f, indent=2, ensure_ascii=False)
            f.write("\n")
        print(f"Eingetragen: SportDesk-Statuszeile in {SETTINGS} (Abo-Limits aufs Display)")
        print("Gilt ab der naechsten Antwort von Claude Code.")
        return
    approvals = "--approvals" in sys.argv
    wait = 30
    if "--wait" in sys.argv:
        wait = max(5, min(120, int(sys.argv[sys.argv.index("--wait") + 1])))
    data = {}
    if os.path.exists(SETTINGS):
        with open(SETTINGS, encoding="utf-8") as f:
            data = json.load(f)
        shutil.copy2(SETTINGS, SETTINGS + ".bak-sportdesk")
    hooks = data.setdefault("hooks", {})
    strip(hooks)
    if not remove:
        cmd = f'{python_cmd()} "{HOOK}"'
        for ev in EVENTS:
            entry = {"hooks": [{"type": "command", "command": cmd, "timeout": 5}]}
            if ev in TOOL_EVENTS:
                entry = {"matcher": "*", **entry}
            hooks.setdefault(ev, []).append(entry)
        if approvals:
            hooks.setdefault("PermissionRequest", []).append({"matcher": "*", "hooks": [
                {"type": "command", "command": f"{cmd} --wait {wait}", "timeout": wait + 10}]})
    if not hooks:
        del data["hooks"]
    if remove:
        set_statusline(data, True)
    os.makedirs(os.path.dirname(SETTINGS), exist_ok=True)
    with open(SETTINGS, "w", encoding="utf-8") as f:
        json.dump(data, f, indent=2, ensure_ascii=False)
        f.write("\n")
    print(("Entfernt" if remove else "Eingetragen") + f": SportDesk-Hooks in {SETTINGS}")
    if not remove:
        if approvals:
            print(f"Genehmigungen auf dem Display: an (Wartezeit {wait} s, danach Dialog am PC)")
        else:
            print("Genehmigungen auf dem Display: aus (einschalten mit --approvals)")
        print("Gilt fuer neu gestartete Claude-Code-Sessions.")


if __name__ == "__main__":
    main()
