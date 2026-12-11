"""Beispiel-Benachrichtigungen ans Display schicken (ueber das laufende SportDesk Link).

    python3 notify_test.py            drei Beispiele nacheinander
    python3 notify_test.py "Titel" "Text"
"""
import json
import socket
import sys
import time

SAMPLES = [
    {"k": "discord", "ti": "Lena", "sub": "Gaming · #allgemein", "tx": "Kommst du heute Abend noch online?"},
    {"k": "football", "ti": "TOR! Bayern 2:1 Dortmund", "sub": "67'", "tx": "Musiala (Vorlage: Kane)"},
    {"k": "claude-wait", "ti": "Claude wartet auf dich", "sub": "screen", "tx": "Claude needs your permission to use Bash",
     "act": "claude", "dur": 12000},
]


def send(msg):
    msg = {"t": "ntf", **msg}
    with socket.create_connection(("127.0.0.1", 47811), timeout=1) as s:
        s.sendall(json.dumps(msg).encode() + b"\n")


if __name__ == "__main__":
    if len(sys.argv) >= 3:
        send({"k": "info", "ti": sys.argv[1], "tx": sys.argv[2]})
    else:
        for m in SAMPLES:
            send(m)
            time.sleep(1.5)
