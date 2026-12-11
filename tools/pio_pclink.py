# PlatformIO-Hook: Das Begleitprogramm (tools/pclink) haelt den USB-Port offen. Vor dem Hochladen legen wir
# ~/.sportdesk/pclink.pause an - pclink schliesst dann den Port -, danach wird die Datei wieder entfernt.
# (Benutzerordner statt Projekt, weil der Mac-Autostart aus einer Kopie von pclink laeuft.)
import os
import time

Import("env")  # noqa: F821  (von PlatformIO bereitgestellt)

PAUSE = os.path.join(os.path.expanduser("~"), ".sportdesk", "pclink.pause")


def before_upload(source, target, env):
    os.makedirs(os.path.dirname(PAUSE), exist_ok=True)
    with open(PAUSE, "w") as f:
        f.write("upload")
    time.sleep(2.0)   # pclink prueft die Datei jede halbe Sekunde


def after_upload(source, target, env):
    try:
        os.remove(PAUSE)
    except OSError:
        pass


env.AddPreAction("upload", before_upload)  # noqa: F821
env.AddPostAction("upload", after_upload)  # noqa: F821
