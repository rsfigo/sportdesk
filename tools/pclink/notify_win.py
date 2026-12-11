"""Discord-Nachrichten ueber die offizielle Windows-Benachrichtigungs-API (UserNotificationListener).

Liest nur die Benachrichtigungen, die Windows ohnehin anzeigt (keine Tokens, keine Client-Mods).
Voraussetzung: Windows-Einstellungen > Datenschutz > Benachrichtigungen: Zugriff fuer Apps erlaubt
(laut Plan bereits erteilt). Discord zeigt keine Benachrichtigung, wenn es im Vordergrund ist oder
der Kanal stummgeschaltet ist - dann kommt auch auf dem Display nichts.

NICHT AUF WINDOWS GETESTET (auf dem Mac geschrieben). Faellt beim Start mit einer Meldung im Log
auf "aus" zurueck, falls etwas nicht passt - der Rest von pclink laeuft weiter.
"""
import logging
import re

from textutil import display_text

log = logging.getLogger("discord")

try:
    from winrt.windows.ui.notifications import KnownNotificationBindings, NotificationKinds
    from winrt.windows.ui.notifications.management import (
        UserNotificationListener,
        UserNotificationListenerAccessStatus,
    )
except ImportError as e:   # pragma: no cover
    UserNotificationListener = None
    _IMPORT_ERROR = e

APPS = ("discord",)   # App-Namen (klein), deren Benachrichtigungen weitergereicht werden
# Discord-Titel auf Servern: "Name (#kanal, Server)" - in DMs nur "Name"
TITLE_RE = re.compile(r"^(?P<who>.+?) \((?P<chan>#[^,]+), (?P<server>.+)\)$")


class Notifications:
    def __init__(self):
        self.listener = None
        self.seen = set()
        self.first = True
        self.disabled = False

    async def init(self):
        if UserNotificationListener is None:
            log.info("Discord aus: winrt-Pakete fehlen (%s) - siehe requirements-win.txt", _IMPORT_ERROR)
            self.disabled = True
            return
        try:
            self.listener = UserNotificationListener.current
            status = self.listener.get_access_status()
            if status != UserNotificationListenerAccessStatus.ALLOWED:
                # request_access_async muss aus einem UI-Thread kommen - hier nur Hinweis ins Log
                log.warning("Discord aus: kein Zugriff auf Benachrichtigungen (Status %s). Windows-Einstellungen > "
                            "Datenschutz und Sicherheit > Benachrichtigungen > Apps den Zugriff erlauben.", status)
                self.disabled = True
        except Exception as e:
            log.warning("Discord aus: %s", e)
            self.disabled = True

    async def poll(self):
        """-> Liste neuer Display-Nachrichten {"t":"ntf","k":"discord",...}"""
        if self.disabled or self.listener is None:
            return []
        out = []
        notifs = await self.listener.get_notifications_async(NotificationKinds.TOAST)
        current = set()
        for n in notifs:
            nid = n.id
            current.add(nid)
            if nid in self.seen:
                continue
            self.seen.add(nid)
            if self.first:
                continue   # beim Start schon vorhandene nicht nachmelden
            try:
                app = (n.app_info.display_info.display_name or "").strip()
            except Exception:
                app = ""
            if not any(a in app.lower() for a in APPS):
                continue
            try:
                binding = n.notification.visual.get_binding(KnownNotificationBindings.toast_generic)
                texts = [t.text for t in binding.get_text_elements()] if binding else []
            except Exception as e:
                log.debug("Benachrichtigung nicht lesbar: %s", e)
                continue
            if not texts:
                continue
            title, body = texts[0], " ".join(texts[1:])
            sub = ""
            m = TITLE_RE.match(title)
            if m:
                title = m.group("who")
                sub = f"{m.group('server')} · {m.group('chan')}"
            out.append({"t": "ntf", "k": "discord", "key": f"dc-{nid}",
                        "ti": display_text(title, 60), "tx": display_text(body, 140),
                        "sub": display_text(sub, 50), "dur": 8000})
        self.seen &= current   # weggeklickte Benachrichtigungen kommen nicht wieder (IDs sind eindeutig)
        self.first = False
        return out
