"""Statuszeile fuer Claude Code: reicht die offiziellen Abo-Limits (rate_limits) an SportDesk Link weiter.

Claude Code ruft die Statuszeile nach jeder Antwort auf und gibt ihr JSON auf stdin - darin steht bei
Pro/Max-Abos rate_limits.five_hour / seven_day (Prozent verbraucht, Reset-Zeit). Mehr liest SportDesk nicht.

Ausgabe: War vorher schon eine eigene Statuszeile eingerichtet, wird sie mit denselben Daten aufgerufen
und ihre Ausgabe unveraendert durchgereicht (claude_setup.py merkt sie sich in --chain). Sonst bleibt die
Statuszeile leer - Claude Code sieht aus wie vorher.

Laeuft SportDesk Link nicht, passiert nichts. Nur Standardbibliothek.
"""
import json
import socket
import subprocess
import sys

PORT = 47811
KEEP = ("session_id", "rate_limits", "model", "version")


def main():
    raw = sys.stdin.buffer.read()
    try:
        ev = json.loads(raw or b"{}")
        out = {k: ev[k] for k in KEEP if k in ev}
        out["hook_event_name"] = "StatusLine"
        with socket.create_connection(("127.0.0.1", PORT), timeout=0.3) as s:
            s.sendall(json.dumps(out).encode("utf-8") + b"\n")
    except Exception:
        pass
    if "--chain" in sys.argv:
        cmd = sys.argv[sys.argv.index("--chain") + 1]
        try:
            r = subprocess.run(cmd, shell=True, input=raw, capture_output=True, timeout=10)   # Befehl stammt aus der eigenen settings.json
            sys.stdout.buffer.write(r.stdout)
        except Exception:
            pass


if __name__ == "__main__":
    main()
    sys.exit(0)
