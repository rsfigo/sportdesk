"""Abo-Limits (5 h / Woche) selbst abfragen, wenn gerade kein Claude im Terminal sie meldet.

Weg: die offizielle Claude-Code-Kommandozeile im Druckmodus mit JSON-Ausgabe
    claude -p --model haiku --output-format stream-json --verbose ...
Claude Code gibt dabei ein "rate_limit_event" mit den Fenstern aus (Auslastung 0-1, Reset-Zeit). Es meldet
sich mit dem eigenen Login an - SportDesk liest weder Zugangsdaten noch interne Schnittstellen.

Kosten: eine winzige Anfrage an das kleinste Modell (wenige tausend Tokens, ohne Werkzeuge, ohne MCP, ohne
Hooks, ohne gespeicherte Sitzung). Sie zaehlt minimal aufs Abo-Limit. Darum nur, wenn der Stand veraltet ist
und Claude gerade genutzt wird (siehe pclink.limits_task).

Abschalten: Datei ~/.sportdesk/limits_off anlegen.
"""
import json
import logging
import os
import shutil
import subprocess
import sys

log = logging.getLogger("claude")

HOME = os.path.expanduser("~")
WORKDIR = os.path.join(HOME, ".sportdesk", "limits")   # leerer Ordner: keine Projekt-Einstellungen, keine CLAUDE.md
OFF_FILE = os.path.join(HOME, ".sportdesk", "limits_off")
TIMEOUT_S = 90


def enabled():
    return not os.path.exists(OFF_FILE)


def find_claude():
    """Pfad zur claude-Kommandozeile. Autostart (LaunchAgent/Windows) hat oft einen kurzen PATH."""
    p = shutil.which("claude")
    if p:
        return p
    win = sys.platform == "win32"
    for c in ([os.path.join(HOME, ".local", "bin", "claude.exe"),
               os.path.join(os.environ.get("APPDATA", ""), "npm", "claude.cmd")] if win else
              [os.path.join(HOME, ".local", "bin", "claude"), os.path.join(HOME, ".claude", "local", "claude"),
               "/opt/homebrew/bin/claude", "/usr/local/bin/claude"]):
        if c and os.path.isfile(c):
            return c
    return None


def parse(lines):
    """stream-json-Zeilen -> rate_limits im Format der Statuszeile ({"five_hour": {...}, ...}) oder None."""
    for line in lines:
        try:
            d = json.loads(line)
        except ValueError:
            continue
        if not isinstance(d, dict) or d.get("type") != "rate_limit_event":
            continue
        wins = (d.get("rate_limit_info") or {}).get("unifiedWindows")
        if not isinstance(wins, dict):
            continue
        out = {}
        for k in ("five_hour", "seven_day"):
            w = wins.get(k)
            if not isinstance(w, dict):
                continue
            try:
                out[k] = {"used_percentage": round(float(w["utilization"]) * 100, 1),
                          "resets_at": int(w["resetsAt"])}
            except (KeyError, TypeError, ValueError):
                continue
        if out:
            return out
    return None


def fetch():
    """Blockiert bis zu TIMEOUT_S - im Thread aufrufen. -> rate_limits oder None."""
    exe = find_claude()
    if not exe:
        log.info("Limits: claude-Kommandozeile nicht gefunden")
        return None
    os.makedirs(WORKDIR, exist_ok=True)
    cmd = [exe, "-p", "--model", "haiku", "--output-format", "stream-json", "--verbose",
           "--no-session-persistence", "--strict-mcp-config", "--setting-sources", "project", "--tools", ""]
    kw = {}
    if sys.platform == "win32":
        kw["creationflags"] = 0x08000000   # CREATE_NO_WINDOW: kein Konsolenfenster
    try:
        r = subprocess.run(cmd, input=b"Antworte nur mit: OK", capture_output=True, cwd=WORKDIR,
                           timeout=TIMEOUT_S, shell=exe.lower().endswith(".cmd"), **kw)
    except (OSError, subprocess.TimeoutExpired) as e:
        log.info("Limits: Abfrage fehlgeschlagen (%s)", e.__class__.__name__)
        return None
    rl = parse(r.stdout.decode("utf-8", "replace").splitlines())
    if rl is None:
        log.info("Limits: keine Angaben erhalten (Exit %s)", r.returncode)
    return rl
