"""USB-Seriell-Verbindung zum SportDesk.

- findet das Geraet selbst (Espressif USB-ID 303A), verbindet automatisch neu
- Zeilen "#J{json}" sind Nachrichten, alles andere ist Geraete-Log (-> device.log)
- sendet erst, wenn die Firmware laeuft (eine eigene Zeile kam): Daten waehrend des Starts koennen den
  USB-Empfang des ESP32-S3 blockieren. Meldet sich das Geraet neu (Bootmeldung), wird bis "Bereit." gewartet.
- solange ~/.sportdesk/pclink.pause existiert (PlatformIO laedt Firmware hoch), bleibt der Port frei
"""
import json
import logging
import os
import sys
import threading
import time

import serial
import serial.tools.list_ports

HERE = os.path.dirname(os.path.abspath(__file__))
# im Benutzerordner, nicht im Projekt: der Mac-Autostart laeuft aus einer Kopie (siehe autostart_mac.sh)
PAUSE_FILE = os.path.join(os.path.expanduser("~"), ".sportdesk", "pclink.pause")
DEVICE_LOG = os.path.join(HERE, "device.log")
ESPRESSIF_VID = 0x303A

log = logging.getLogger("link")


def find_port():
    for p in serial.tools.list_ports.comports():
        if p.vid == ESPRESSIF_VID:
            return p.device
    return None


def paused():
    try:
        return time.time() - os.path.getmtime(PAUSE_FILE) < 300   # alte Pause-Datei (Abbruch) ignorieren
    except OSError:
        return False


class Link:
    def __init__(self, on_message, on_connect):
        self.on_message = on_message      # (dict) -> None, aus dem Lese-Thread
        self.on_connect = on_connect      # () -> None, nach jedem (Wieder-)Verbinden
        self.ser = None
        self.ready = False                # Firmware laeuft -> Senden erlaubt
        self.wlock = threading.Lock()
        self.devlog = None
        self.running = True
        self.last_rx = 0.0                # letzte Daten vom Geraet (monotonic)
        self.partial = False              # letzter Schreibversuch evtl. nur halb angekommen
        self.timeout_logged = 0.0
        threading.Thread(target=self._reader, name="serial", daemon=True).start()

    @property
    def connected(self):
        return self.ser is not None and self.ready

    def _set_ready(self, ready):
        if ready == self.ready:
            return
        self.ready = ready
        if ready:
            log.info("Geraet bereit")
            try:
                self.on_connect()
            except Exception:
                log.exception("on_connect")

    # ---------- Schreiben ----------
    def send(self, msg: dict):
        line = "#J" + json.dumps(msg, ensure_ascii=False, separators=(",", ":")) + "\n"
        self.send_raw(line.encode("utf-8"))

    def send_raw(self, data: bytes):
        ser = self.ser
        if not ser or not self.ready:
            return False
        try:
            with self.wlock:
                if self.partial:          # halbe Zeile vom Zeitlimit abschliessen: das Geraet verwirft sie
                    data = b"\n" + data
                ser.write(data)
                self.partial = False
            return True
        except serial.SerialTimeoutException:
            # Geraet nimmt gerade nichts an (z. B. kurz beschaeftigt). Nicht trennen: Schliessen und neu Oeffnen
            # des Ports kann den ESP32-S3 am Mac neu starten. Nachricht verwerfen, die naechste kommt bald.
            # Erst wenn auch nichts mehr vom Geraet kommt, ist es wirklich weg.
            self.partial = True
            now = time.monotonic()
            if now - self.last_rx > 20:
                log.warning("Geraet antwortet seit %.0f s nicht - trenne", now - self.last_rx)
                self._close()
            elif now - self.timeout_logged > 60:
                self.timeout_logged = now
                log.info("Geraet nimmt kurz nichts an - Nachricht verworfen, Verbindung bleibt")
            return False
        except (serial.SerialException, OSError) as e:
            log.warning("Schreiben fehlgeschlagen: %s", e)
            self._close()
            return False

    # ---------- Lesen / Verbinden ----------
    def _open(self):
        port = find_port()
        if not port:
            return False
        try:
            # Der ESP32-S3 startet neu, sobald DTR=0 und RTS=1 anliegen.
            # Windows setzt beide Leitungen beim Oeffnen gleichzeitig -> False/False ist sicher.
            # macOS/pyserial setzt erst DTR, dann RTS -> kurz DTR=0/RTS=1 = Reset. Dort daher die
            # Leitungen nicht anfassen (macOS oeffnet mit DTR=1/RTS=1, das loest keinen Reset aus).
            s = serial.Serial()
            s.port = port
            s.baudrate = 115200
            s.timeout = 0.5
            s.write_timeout = 2
            if sys.platform == "win32":
                s.dtr = False
                s.rts = False
            s.open()
        except (serial.SerialException, OSError) as e:
            log.debug("Port %s nicht verfuegbar: %s", port, e)
            return False
        self.ser = s
        self.ready = False
        self.partial = False
        self.last_rx = time.monotonic()
        log.info("Verbunden mit %s - warte auf Lebenszeichen der Firmware", port)
        return True

    def _close(self):
        self.ready = False
        s, self.ser = self.ser, None
        if s:
            try:
                s.close()
            except Exception:
                pass
            log.info("Verbindung getrennt")

    def _write_devlog(self, text):
        try:
            if self.devlog is None or self.devlog.closed:
                if os.path.exists(DEVICE_LOG) and os.path.getsize(DEVICE_LOG) > 2_000_000:
                    os.replace(DEVICE_LOG, DEVICE_LOG + ".1")
                self.devlog = open(DEVICE_LOG, "a", encoding="utf-8", buffering=1)
            self.devlog.write(time.strftime("%H:%M:%S ") + text + "\n")
            if self.devlog.tell() > 2_000_000:
                self.devlog.close()
        except OSError:
            pass

    def _reader(self):
        buf = b""
        while self.running:
            if paused():
                if self.ser:
                    log.info("Pause (Firmware-Upload) - gebe Port frei")
                    self._close()
                time.sleep(0.5)
                continue
            if not self.ser:
                if not self._open():
                    time.sleep(2)
                    continue
                buf = b""
            try:
                chunk = self.ser.read(4096)
            except (serial.SerialException, OSError, TypeError, AttributeError):
                self._close()
                time.sleep(1)
                continue
            if not chunk:
                continue
            self.last_rx = time.monotonic()
            buf += chunk
            while b"\n" in buf:
                raw, buf = buf.split(b"\n", 1)
                line = raw.decode("utf-8", "replace").rstrip("\r")
                if line.startswith("ESP-ROM") or line.startswith("=== SportDesk startet"):
                    self.ready = False            # Geraet startet neu: nichts senden bis "Bereit."
                elif line == "Bereit." or line.startswith("#J") or line.startswith("Status:"):
                    self._set_ready(True)
                if line.startswith("#J"):
                    try:
                        msg = json.loads(line[2:])
                    except ValueError:
                        continue
                    try:
                        self.on_message(msg)
                    except Exception:
                        log.exception("Nachricht %s", line[:80])
                elif line:
                    self._write_devlog(line)
            if len(buf) > 65536:
                buf = b""
