"""Claude Code fuer das Display: Sessions, Agents, Verbrauch.

Quellen (beide offiziell, beide nur lokal):
- Hooks von Claude Code (claude_hook.py leitet sie an 127.0.0.1 weiter) -> Live-Status jeder Session:
  laeuft / wartet auf Genehmigung / fertig / bereit, aktuelles Werkzeug, gestartete Agents.
- Session-Protokolle unter ~/.claude/projects/**.jsonl -> Titel, Projekt und Token-Verbrauch
  (message.usage jeder Antwort). Gezaehlt wird nur, was dort steht; Limits werden nicht geschaetzt.

Ohne Hooks zeigt das Display die Sessions nur mit "zuletzt aktiv" (Status unbekannt).

Abo-Limits (5 h, 7 Tage): nur aus der offiziellen Statuszeile von Claude Code (rate_limits, nur bei
Pro/Max-Abo und erst nach der ersten Antwort einer Session) - claude_statusline.py leitet sie weiter.
Ohne diese Quelle zeigt das Display keinen Prozentwert (nichts wird geschaetzt).

Gesamtverbrauch: Summe ueber alle vorhandenen Protokolle. Weil Claude Code alte Protokolle loescht,
merkt sich ~/.sportdesk/claude_days.json die Summe pro Tag - so sinkt die Gesamtzahl nie.
"""
import glob
import json
import logging
import os
import time

from textutil import display_text

log = logging.getLogger("claude")

PROJECTS = os.path.join(os.path.expanduser("~"), ".claude", "projects")
SCAN_S = 1.0              # Protokolle jede Sekunde auf neue Zeilen pruefen (321 Dateien: ~50 ms, gelesen wird nur Neues)
AGENT_SHOW_S = 600        # beendete Agents noch 10 min zeigen
RECENT_S = 3 * 3600       # Sessions nur zeigen, wenn in den letzten 3 h etwas passiert ist
ENDED_KEEP_S = 120        # beendete Sessions noch kurz zeigen
MAX_SESSIONS = 6
WINDOW_S = 5 * 3600       # "letzte 5 h" (reine Summe, keine Limit-Schaetzung)
LEDGER = os.path.join(os.path.expanduser("~"), ".sportdesk", "claude_days.json")
LEDGER_SAVE_S = 60
LIMITS_FILE = os.path.join(os.path.expanduser("~"), ".sportdesk", "claude_limits.json")   # letzter Stand der Abo-Limits

AGENT_TOOLS = ("Task", "Agent")
DONE_NOTIFY_S = 15        # "fertig"-Meldung nur, wenn Claude mindestens so lange gearbeitet hat
ORDER = {"wait": 0, "run": 1, "err": 2, "done": 3, "idle": 4, "end": 5, "?": 6}


def _day_start():
    t = time.localtime()
    return time.mktime((t.tm_year, t.tm_mon, t.tm_mday, 0, 0, 0, 0, 0, -1))


def _ts(s):
    """ISO-Zeit aus dem Protokoll -> Unix-Zeit."""
    try:
        import datetime
        return datetime.datetime.fromisoformat(s.replace("Z", "+00:00")).timestamp()
    except (ValueError, AttributeError):
        return 0.0


def _tool_text(name, inp):
    """Kurzbeschreibung des Werkzeugaufrufs, z.B. 'Bash: npm test'."""
    inp = inp or {}
    arg = ""
    for k in ("description", "command", "file_path", "pattern", "url", "query", "prompt"):
        v = inp.get(k)
        if isinstance(v, str) and v:
            arg = os.path.basename(v) if k == "file_path" else v
            break
    return f"{name}: {arg}" if arg else name


class Session:
    def __init__(self, sid):
        self.id = sid
        self.title = ""
        self.cwd = ""
        self.state = "?"          # siehe ORDER
        self.detail = ""
        self.changed = 0.0        # letzte Statusaenderung (Hook) bzw. letzte Protokollzeile
        self.hooked = False
        self.agents = {}          # tool_use_id -> [Beschreibung, "run"/"done", Zeit]
        self.run_since = 0.0      # Beginn der aktuellen Arbeitsphase
        self.tokens_day = 0
        self.app = {}             # Programm der Sitzung (aus dem Hook): Bundle-ID, TERM_PROGRAM, ...


class Claude:
    def __init__(self):
        self.sessions = {}
        self.files = {}           # Pfad -> (Lese-Position, mtime)
        self.seen = set()         # (message.id, requestId): Usage nur einmal zaehlen
        self.usage = []           # (Zeit, Input, Output, Cache-Schreiben, Cache-Lesen, Session) der letzten 24 h
        self.agents = {}          # agentId -> {"sid", "desc", "tok", "done", "at"} aus subagents/*.jsonl + .meta.json
        self.limits = self._load_limits()   # rate_limits aus der Statuszeile + Empfangszeit (ueberlebt Neustarts)
        self.statusline_seen = False
        self.scan_at = 0.0
        self.hooks_seen = False
        self.version = 0          # aendert sich bei jeder Aenderung (pclink sendet dann sofort)
        self.notifications = []   # Meldungen fuers Display ("ntf"), pclink holt sie ab
        self.days = {}            # lokales Datum "JJJJ-MM-TT" -> Tokens laut Protokollen
        self.ledger = self._load_ledger()
        self.ledger_saved = time.time()
        self.ledger_dirty = False

    @staticmethod
    def _load_ledger():
        try:
            with open(LEDGER, encoding="utf-8") as f:
                d = json.load(f)
            return {k: int(v) for k, v in d.items()}
        except (OSError, ValueError, AttributeError):
            return {}

    def _total(self):
        """Gesamt-Tokens: pro Tag das Maximum aus Protokollen und gemerkter Summe."""
        now = time.time()
        for day, n in self.days.items():
            if n > self.ledger.get(day, 0):
                self.ledger[day] = n
                self.ledger_dirty = True
        if self.ledger_dirty and now - self.ledger_saved > LEDGER_SAVE_S:
            try:
                os.makedirs(os.path.dirname(LEDGER), exist_ok=True)
                tmp = LEDGER + ".tmp"
                with open(tmp, "w", encoding="utf-8") as f:
                    json.dump(self.ledger, f, sort_keys=True, indent=0)
                os.replace(tmp, LEDGER)
                self.ledger_dirty = False
            except OSError as e:
                log.warning("Tages-Summen nicht gespeichert: %s", e)
            self.ledger_saved = now
        return sum(self.ledger.values())

    def _session(self, sid):
        s = self.sessions.get(sid)
        if s is None:
            s = self.sessions[sid] = Session(sid)
        return s

    # ---------- Hooks ----------
    def on_hook(self, ev):
        sid = ev.get("session_id")
        name = ev.get("hook_event_name", "")
        if not sid or not name:
            return
        self.hooks_seen = True
        s = self._session(sid)
        if not s.hooked:
            log.info("Claude-Session per Hook: %s (%s)", sid[:8], name)
        s.hooked = True
        if ev.get("cwd"):
            s.cwd = ev["cwd"]
        if isinstance(ev.get("app"), dict):
            s.app = {str(k): str(v)[:80] for k, v in ev["app"].items()}
        now = time.time()
        tool = ev.get("tool_name", "")
        tinp = ev.get("tool_input") or {}
        before = s.state

        if name == "SessionStart":
            s.state, s.detail = "idle", "Bereit"
        elif name == "UserPromptSubmit":
            s.state, s.detail = "run", "Denkt nach …"
            s.agents = {k: a for k, a in s.agents.items() if a[1] == "run"}
        elif name == "PreToolUse":
            s.state, s.detail = "run", _tool_text(tool, tinp)
            if tool in AGENT_TOOLS:
                key = ev.get("tool_use_id") or tinp.get("description") or str(now)
                desc = tinp.get("description") or tinp.get("subagent_type") or "Agent"
                s.agents[key] = [desc, "run", now]
        elif name in ("PostToolUse", "PostToolUseFailure"):
            if s.state == "wait":
                s.state = "run"
            if tool in AGENT_TOOLS:
                key = ev.get("tool_use_id") or tinp.get("description")
                if key in s.agents:
                    s.agents[key][1] = "done"
                    s.agents[key][2] = now
        elif name == "Notification":
            msg = ev.get("message", "")
            kind = ev.get("notification_type", "")
            if kind == "permission_prompt" or "permission" in msg.lower():
                s.state, s.detail = "wait", msg or "Wartet auf Genehmigung"
            elif kind == "idle_prompt" or "waiting for your input" in msg.lower():
                s.state, s.detail = "done", "Wartet auf deine Eingabe"
            else:
                s.detail = msg or s.detail
        elif name == "Stop":
            s.state, s.detail = "done", "Fertig"
        elif name == "StopFailure":
            s.state, s.detail = "err", ev.get("error") or ev.get("message") or "Fehler"
        elif name == "SubagentStop":
            pass   # welcher Agent fertig ist, sagt PostToolUse
        elif name == "SessionEnd":
            s.state, s.detail = "end", "Beendet"
        else:
            return
        s.changed = now
        self.version += 1
        self._notify(s, before, now)

    def _notify(self, s, before, now):
        """Meldung bei Statuswechsel: wartet (immer), fertig (nach laengerer Arbeit), Fehler."""
        if s.state in ("run", "wait") and before not in ("run", "wait"):
            s.run_since = now
        if s.state == before:
            return
        name = display_text(s.title or os.path.basename(s.cwd.rstrip("/\\")) or "Claude Code", 60)
        key = "cl-" + s.id
        if s.state == "wait":
            self.notifications.append({"t": "ntf", "k": "claude-wait", "key": key, "ti": "Claude wartet auf dich",
                                       "tx": display_text(s.detail, 90), "sub": name, "dur": 20000, "act": "claude"})
        elif s.state == "done" and before in ("run", "wait") and now - s.run_since >= DONE_NOTIFY_S:
            mins = int((now - s.run_since) // 60)
            took = f"{mins} min" if mins else f"{int(now - s.run_since)} s"
            self.notifications.append({"t": "ntf", "k": "claude", "key": key, "ti": "Claude ist fertig",
                                       "tx": f"Hat {took} gearbeitet - wartet auf deine nächste Nachricht",
                                       "sub": name, "dur": 8000, "act": "claude"})
        elif s.state == "err":
            self.notifications.append({"t": "ntf", "k": "claude-err", "key": key, "ti": "Claude: Fehler",
                                       "tx": display_text(s.detail, 90), "sub": name, "dur": 12000, "act": "claude"})

    @staticmethod
    def _load_limits():
        try:
            with open(LIMITS_FILE, encoding="utf-8") as f:
                d = json.load(f)
            return d if isinstance(d.get("rl"), dict) and d.get("at") else None
        except (OSError, ValueError, AttributeError):
            return None

    def on_statusline(self, ev):
        """Daten der Claude-Code-Statuszeile (claude_statusline.py): Abo-Limits."""
        if not self.statusline_seen:
            log.info("Statuszeile meldet sich (Abo-Limits: %s)", "ja" if ev.get("rate_limits") else "keine")
        self.statusline_seen = True
        rl = ev.get("rate_limits")
        if isinstance(rl, dict) and rl:
            self.set_limits(rl)
        elif self.limits is None:
            self.version += 1

    def set_limits(self, rl):
        """Abo-Limits uebernehmen (Statuszeile oder eigene Abfrage) und fuer Neustarts merken."""
        self.limits = {"rl": rl, "at": time.time()}
        self.version += 1
        try:
            os.makedirs(os.path.dirname(LIMITS_FILE), exist_ok=True)
            with open(LIMITS_FILE, "w", encoding="utf-8") as f:
                json.dump(self.limits, f)
        except OSError:
            pass

    def limits_age(self):
        return time.time() - self.limits["at"] if self.limits else None

    def limits_expired(self):
        """Ein gemeldetes Fenster ist inzwischen zurueckgesetzt -> neuer Stand sinnvoll."""
        now = time.time()
        for w in ((self.limits or {}).get("rl") or {}).values():
            if isinstance(w, dict) and 0 < float(w.get("resets_at") or 0) <= now:
                return True
        return False

    def last_activity(self):
        """Zeit der letzten Claude-Anfrage laut Protokollen (Terminal, Desktop-App, ...) oder 0."""
        return max((x[0] for x in self.usage), default=0)

    def _limits_msg(self):
        """-> {"st": "ok"|"none"|"nosub", "h5": [Prozent, Sekunden bis Reset], "d7": [...], "age": s}"""
        now = time.time()
        if not self.limits:
            return {"st": "nosub" if self.statusline_seen else "none"}
        out = {"st": "ok", "age": int(now - self.limits["at"]) // 60 * 60}   # minutengenau: Nachricht aendert sich nicht jede Sekunde
        for src, dst in (("five_hour", "h5"), ("seven_day", "d7")):
            w = self.limits["rl"].get(src)
            if not isinstance(w, dict):
                continue
            try:
                pct = float(w.get("used_percentage"))
                reset = float(w.get("resets_at") or 0)
            except (TypeError, ValueError):
                continue
            if reset and reset <= now:
                out[dst] = [0, -1]      # Fenster abgelaufen: neuer Wert kommt mit der naechsten Antwort
                continue
            out[dst] = [round(max(0.0, min(100.0, pct)), 1), int(reset - now) // 60 * 60 if reset else -1]
        if "h5" not in out and "d7" not in out:
            out["st"] = "nosub"
        else:
            # Claude Code laesst ein Fenster weg, sobald sein Reset vorbei ist (Doku Statuszeile): dann ist es
            # zurueckgesetzt, der neue Stand kommt mit der naechsten Antwort - nicht einfach verschwinden lassen
            for dst in ("h5", "d7"):
                out.setdefault(dst, [0, 0])
        return out

    def take_notifications(self):
        out, self.notifications = self.notifications, []
        return out

    # ---------- Protokolle ----------
    def _scan(self):
        now = time.time()
        for path in glob.glob(os.path.join(PROJECTS, "**", "*.jsonl"), recursive=True):
            try:
                st = os.stat(path)
            except OSError:
                continue
            pos, mtime = self.files.get(path, (0, 0))
            if st.st_mtime == mtime or st.st_size == pos:
                continue
            if st.st_size < pos:
                pos = 0                       # Datei neu geschrieben
            self.files[path] = (self._read(path, pos, now), st.st_mtime)

    def _agent(self, path):
        """Agent zu subagents/agent-<id>.jsonl (Beschreibung und Status aus agent-<id>.meta.json)."""
        aid = os.path.basename(path)[6:-6]
        a = self.agents.get(aid)
        if a is None:
            a = self.agents[aid] = {"sid": "", "desc": "Agent", "tok": 0, "done": False, "at": 0.0}
        try:
            with open(path[:-6] + ".meta.json", encoding="utf-8") as f:
                m = json.load(f)
            a["desc"] = m.get("description") or m.get("agentType") or "Agent"
            a["done"] = bool(m.get("finished"))
        except (OSError, ValueError):
            pass
        return aid, a

    def _read(self, path, pos, now):
        sub = os.sep + "subagents" + os.sep in path
        agent = self._agent(path) if sub and os.path.basename(path).startswith("agent-") else None
        try:
            with open(path, "rb") as f:
                f.seek(pos)
                data = f.read()
        except OSError:
            return pos
        end = data.rfind(b"\n")
        if end < 0:
            return pos
        for raw in data[:end].split(b"\n"):
            if b'"assistant"' not in raw and b'"custom-title"' not in raw:
                continue                      # schneller Vorfilter (814 MB in ~2 s)
            try:
                d = json.loads(raw)
            except ValueError:
                continue
            t = d.get("type")
            sid = d.get("sessionId")
            if t == "custom-title" and sid and not sub:
                self._session(sid).title = d.get("customTitle", "")
            elif t == "assistant":
                m = d.get("message") or {}
                u = m.get("usage")
                if not u:
                    continue
                key = (m.get("id"), d.get("requestId"))
                if key in self.seen:
                    continue
                self.seen.add(key)
                ts = _ts(d.get("timestamp", ""))
                i, o = u.get("input_tokens", 0) or 0, u.get("output_tokens", 0) or 0
                cw, cr = u.get("cache_creation_input_tokens", 0) or 0, u.get("cache_read_input_tokens", 0) or 0
                total = i + o + cw + cr
                if ts:
                    day = time.strftime("%Y-%m-%d", time.localtime(ts))
                    self.days[day] = self.days.get(day, 0) + total
                if ts > now - 86400:
                    self.usage.append((ts, i, o, cw, cr, sid))
                if agent:
                    agent[1]["tok"] += total
                    agent[1]["sid"] = sid or agent[1]["sid"]
                    agent[1]["at"] = max(agent[1]["at"], ts)
                self.version += 1
                if sid and not sub and ts > now - RECENT_S:
                    s = self._session(sid)
                    if d.get("cwd"):
                        s.cwd = d["cwd"]
                    if not s.hooked and ts > s.changed:
                        s.changed = ts
        return pos + end + 1

    # ---------- Nachricht fuers Display ----------
    def snapshot(self):
        now = time.time()
        if now - self.scan_at >= SCAN_S:
            self.scan_at = now
            try:
                self._scan()
            except Exception:
                log.exception("Protokolle lesen")
        day0 = _day_start()
        self.usage = [x for x in self.usage if x[0] > now - 86400]
        tok = inp = out = cw = cr = req = tok5 = 0
        per = {}
        for ts, i, o, w, r, sid in self.usage:
            total = i + o + w + r
            if ts >= day0:
                tok += total
                inp += i
                out += o
                cw += w
                cr += r
                req += 1
                per[sid] = per.get(sid, 0) + total
            if ts >= now - WINDOW_S:
                tok5 += total

        # Sessions auswaehlen: Hook-Status oder in den letzten Stunden aktiv
        for sid in list(self.sessions):
            s = self.sessions[sid]
            if s.state == "end" and now - s.changed > ENDED_KEEP_S:
                del self.sessions[sid]
        # ohne Aenderung seit 3 h ausblenden - auch "laeuft", falls eine Session ohne SessionEnd abbricht
        vis = [s for s in self.sessions.values() if now - s.changed < RECENT_S]
        vis.sort(key=lambda s: (ORDER.get(s.state, 9), -s.changed))
        out_s = []
        for s in vis[:MAX_SESSIONS]:
            proj = os.path.basename(s.cwd.rstrip("/\\")) if s.cwd else ""
            # Agents: aus den Agent-Protokollen (Beschreibung, laeuft/fertig, Tokens), ergaenzt um per Hook
            # gestartete, deren Protokoll noch fehlt
            ags = []
            for a in self.agents.values():
                if a["sid"] == s.id and (not a["done"] or now - a["at"] < AGENT_SHOW_S):
                    ags.append([a["desc"], "done" if a["done"] else "run", a["at"], a["tok"]])
            known = {a[0] for a in ags}
            for a in s.agents.values():
                if a[0] not in known and (a[1] == "run" or now - a[2] < AGENT_SHOW_S):
                    ags.append([a[0], a[1], a[2], 0])
            ag = [[display_text(a[0], 60), a[1], a[3]] for a in
                  sorted(ags, key=lambda a: (a[1] != "run", -a[2]))][:4]
            out_s.append({
                "n": display_text(s.title or proj or s.id[:8], 60),
                "p": display_text(proj, 40),
                "st": s.state,
                "d": display_text(s.detail, 90) if s.hooked else "",
                "a": int(max(0, now - s.changed)) if s.changed else -1,
                "tk": per.get(s.id, 0),
                "ag": ag,
            })
        return {"t": "cl", "hk": 1 if self.hooks_seen else 0,
                "u": {"tok": tok, "in": inp, "out": out, "cw": cw, "cr": cr, "req": req, "tok5": tok5,
                      "all": self._total()},
                "rl": self._limits_msg(), "s": out_s}
