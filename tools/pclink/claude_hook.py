"""Claude-Code-Hook: leitet das Ereignis an SportDesk Link weiter (nur 127.0.0.1).

Wird von Claude Code bei jedem eingerichteten Hook-Ereignis aufgerufen (JSON auf stdin).
Statusereignisse: gibt nie etwas aus und endet immer mit 0 - Claude Code wird nie beeinflusst.

Genehmigungen (nur mit "--wait N", von claude_setup.py --approvals eingetragen, Ereignis PermissionRequest):
zeigt die Anfrage auf dem Display und wartet bis zu N Sekunden. Erlauben/Ablehnen am Display wird als
Entscheidung an Claude Code zurueckgegeben. Keine Antwort, Display nicht verbunden oder SportDesk Link
laeuft nicht -> keine Ausgabe, Claude Code fragt ganz normal am PC.

Laeuft SportDesk Link nicht, passiert einfach nichts. Nur Standardbibliothek (auch Python 3.8+).
"""
import json
import os
import socket
import sys

PORT = 47811
KEEP = ("session_id", "hook_event_name", "cwd", "tool_name", "tool_use_id", "message",
        "notification_type", "error", "source", "reason")


def wait_arg():
    if "--wait" in sys.argv:
        try:
            return max(5, min(120, int(sys.argv[sys.argv.index("--wait") + 1])))
        except (IndexError, ValueError):
            return 30
    return 0


def main():
    try:
        ev = json.load(sys.stdin)
        out = {k: ev[k] for k in KEEP if k in ev}
        # In welchem Programm laeuft diese Sitzung (Desktop-App, Terminal, VS Code ...)? Damit holt
        # "Claude öffnen" am Display genau dieses Fenster nach vorn. Nur Programmnamen, keine Inhalte.
        app = {k: os.environ[k][:80] for k in ("__CFBundleIdentifier", "TERM_PROGRAM", "CLAUDE_CODE_ENTRYPOINT")
               if os.environ.get(k)}
        if os.environ.get("WT_SESSION"):
            app["wt"] = "1"
        if app:
            out["app"] = app
        wait = wait_arg() if ev.get("hook_event_name") == "PermissionRequest" else 0
        ti = ev.get("tool_input")
        if isinstance(ti, dict):   # nur kurze Felder fuer die Anzeige, keine Dateiinhalte
            out["tool_input"] = {k: v[:400] for k, v in ti.items()
                                 if k in ("description", "command", "file_path", "pattern", "url",
                                          "query", "subagent_type") and isinstance(v, str)}
        if wait:
            out["wait"] = wait
        with socket.create_connection(("127.0.0.1", PORT), timeout=0.3) as s:
            s.sendall(json.dumps(out).encode("utf-8") + b"\n")
            if not wait:
                return
            s.settimeout(wait + 3)
            reply = b""
            while not reply.endswith(b"\n"):
                chunk = s.recv(4096)
                if not chunk:
                    break
                reply += chunk
        decision = json.loads(reply or b"{}").get("decision")
        if decision == "allow":
            result = {"behavior": "allow"}
        elif decision == "deny":
            result = {"behavior": "deny", "message": "Auf dem SportDesk-Display abgelehnt."}
        else:
            return   # keine Entscheidung -> normaler Dialog am PC
        print(json.dumps({"hookSpecificOutput": {"hookEventName": "PermissionRequest", "decision": result}}))
    except Exception:
        pass


if __name__ == "__main__":
    main()
    sys.exit(0)
