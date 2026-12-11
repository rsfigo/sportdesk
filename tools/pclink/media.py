"""Musik: waehlt die passende Umsetzung fuer das Betriebssystem.

Windows: offizielle Medien-API (alle Player, auch Browser)  -> media_win.py
macOS:   AppleScript an Spotify und Apple Music              -> media_mac.py
"""
import sys

if sys.platform == "win32":
    from media_win import Media  # noqa: F401
elif sys.platform == "darwin":
    from media_mac import Media  # noqa: F401
else:
    raise ImportError("SportDesk Link unterstuetzt nur Windows und macOS")
