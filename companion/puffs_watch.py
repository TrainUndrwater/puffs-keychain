#!/usr/bin/env python3
"""
Puffs watching: a short "waiting on you" queue for the keychain.

Every few minutes (15 by default; 5, 15 or 60 from the keychain) the bridge
looks at new mail and the to-do list, asks Claude which items need you, and
keeps each one as a short spoken question ("Dana asked if you can do Friday.
Want me to draft a reply?"). The keychain polls GET /watch for the count.

Rules (owner, 9 Dec):
  * Puffs never sends mail. A yes makes ONE draft per item (puffs_mail), and
    every change replaces that same draft. You send it yourself.
  * Only short lines are spoken; drafts are shown, not read out.
  * Only mail and the to-do list. No calendar, no urgent chime.

Reading mail needs an account that can read: Gmail with an app password
(IMAP) or a Fastmail token with mail access. Gmail sign-in with only the
"compose" permission and drafts-only Fastmail tokens can't read, and are
skipped (the Watching screen says so).

State lives in ~/.config/puffs/watch.json (items, what was seen, settings).
"""
from __future__ import annotations

import datetime as dt
import difflib
import email
import email.header
import email.policy
import email.utils
import json
import re
import threading
import puffs_budget
import time
from pathlib import Path

import puffs_ble
import puffs_mail

STATE_PATH = Path("~/.config/puffs/watch.json").expanduser()
EVERY_CHOICES = (5, 15, 60)
TODO_FILES = ("Lists/To-Do.md", "Lists/To Do.md", "Lists/Todo.md")

CLASSIFY = """You sort a person's new email and to-do items for their tiny voice keychain.
For each item decide if it is waiting on THEM: a real person asked them something,
needs an answer or a decision, or a to-do item that an email would move forward.
Skip newsletters, receipts, notifications, marketing, automated mail and FYIs.
For each item that needs them, write:
  "question": one short spoken line (under 20 words) saying what it is and asking
              if they want a draft, e.g. "Dana asked if you can make Friday. Want me to draft a reply?"
              For an invitation (a party, a meeting, a calendar invite), end with exactly
              "Should I accept on your behalf?", e.g. "Sam invited you to a party Tuesday at 7.
              Should I accept on your behalf?" (Accept or Decline answers the real calendar event; never a draft)
  "title": a 2-5 word label, e.g. "Dana · Friday dinner"
  "to_name": who the email would go to (first name is fine), "to_addr": their address if known
  "subject": the draft's subject ("Re: ..." for replies)
Answer with JSON only: {"items": [{"key": "<the item's key>", "question": ..., "title": ...,
"to_name": ..., "to_addr": ..., "subject": ...}, ...]} listing ONLY the items that need them."""

DRAFT = """Write the email draft for this item, in the person's voice. Short and natural.
Follow the email style guide below exactly if there is one. Plain text only, no subject line,
no placeholders like [Name] unless something is truly unknown. Answer with the body only."""

UNDERSTAND = """The person is answering their voice keychain about one item that's waiting on them
(an email or to-do). Decide what they mean. Answer with JSON only:
{"intent": "yes" | "no" | "edit" | "question" | "handled" | "snooze" | "rule" | "unclear",
 "say": "<a short spoken confirmation, under 10 words; for question: the answer, 1-2 plain sentences, under 40 words>",
 "snooze_hours": <number, only for snooze>, "rule_from": "<sender address or name to stop flagging, only for rule>"}
yes: they want the draft written (e.g. "yes", "sure, reply", "go ahead").
no: they don't want to deal with it now / don't need a reply.
edit: they're saying what the reply should say or how to change the draft ("tell him Friday works", "make it shorter").
handled: it's already dealt with ("I already responded", "he called me", "that's done", "ignore this one").
snooze: remind them later ("remind me tomorrow", "later tonight" -> hours from now).
rule: never flag things like this again ("don't flag emails from this sender").
question: they're asking something (about the email, the thread, a word in it, what to do) or thinking
out loud rather than changing the text ("what is the F5?", "is Friday the 12th?", "should I mention the
battery?"). Answer it in "say" from the item and the draft; if you don't know, say so briefly. The draft
is not changed. Never claim to have sent anything.
unclear: anything else."""

REVISE = """Here is an email draft and what the person said to change about it. Apply the change and
keep everything else as it was. Follow the email style guide if there is one. Plain text only:
paragraphs, never bullet points or lists unless they ask for a list. When they dictate new words, use
their own words and order, only tidied (filler and grammar). Answer with the full new body only."""


# ---------------------------------------------------------------- your own watches
# "Watch for Dana's email about the lease", "tell me if the Lego calendar drops
# under $30": started by voice, confirmed with Watch it (owner, 9 Dec). Stored in
# watch.json with the rest (never in git). Puffs never sends or buys.
WATCH_MAX = 10
WATCH_EVERY = {"15min": 15, "hourly": 60, "daily": 1440}
SOURCE_LABEL = {"mail": "Mail", "todo": "To-do", "web": "Web"}

MATCH = """The person asked their keychain to watch for some things. Here are their watches and some
new emails and to-do items. Which items match a watch? Be strict: only clear matches.
For each match write "question": one short spoken line (under 22 words) saying what came in and asking a
yes/no question about the next step, e.g. "Dana replied about the lease. Want me to draft a reply?", and
"title": a 2-5 word label. Answer with JSON only:
{"matches": [{"watch": "<watch id>", "key": "<item key>", "title": ..., "question": ...}]} (empty list if none)."""

WEB_CHECK = """You check one thing on the web for the person's keychain, once. Search (one or two searches),
then answer with JSON only:
{"latest": "<what you found now, under 36 characters, e.g. '$39.99 at Target'>",
 "hit": true | false,
 "title": "<2-5 word label>",
 "question": "<only when hit: one short spoken line, under 24 words, saying what happened and asking a
              yes/no question about a sensible next step, e.g. 'Lego calendar is $27 at Target. Add it to your
              Christmas list?'>",
 "action": "<only when hit: what to do if they say yes, e.g. 'add Lego advent calendar ($27, Target) to the
             Christmas list'. Never buy, order, send or pay for anything: lists, notes or drafts only.>"}
hit is true only when the watch's condition is met now (and wasn't already reported: see 'reported')."""

PLAN_NEW = """The person told their keychain what to keep an eye on. Turn it into one watch. Answer with
JSON only: {"title": "<2-5 words>", "source": "mail" | "todo" | "web", "what": "<precise description for the
checker>", "every": "15min" | "hourly" | "daily", "until": "<YYYY-MM-DD or empty>", "once": true | false,
"plan": "<one short spoken line ending with 'Watch it?', e.g. 'I'll check the price every morning until
Christmas. Watch it?'>"}
mail and to-do are checked every 15 minutes (every = "15min"). Prices, stock, news and other web things are
checked daily unless they ask otherwise. once: true for a single event (a reply, a delivery, a price drop),
false for a standing watch ("anything from the bank"). If what they said isn't something to watch, answer
{"none": true, "say": "<short spoken reply>"}."""

WATCH_ANSWER = """The person is answering their keychain about a watch it proposed or is running.
Answer with JSON only: {"intent": "yes" | "no" | "change" | "unclear", "every": "15min" | "hourly" | "daily"
(only if they changed how often), "until": "<YYYY-MM-DD, only if they changed when it ends>",
"plan": "<only for change: the new one-line plan ending with 'Watch it?'>", "say": "<short spoken reply>"}
For a proposed watch: yes = start it, no = cancel, change = they want it different ("check it hourly").
For a running watch: yes = keep watching, no = stop it."""


def log(msg: str) -> None:
    try:
        from puffs_sync import log as _log   # the bridge's log file
        _log("watch: " + msg)
    except Exception:
        print(time.strftime("%H:%M:%S"), "watch:", msg, flush=True)


def _hdr(v) -> str:
    try:
        return str(email.header.make_header(email.header.decode_header(v or "")))
    except Exception:
        return str(v or "")


def _text_of(msg) -> str:
    if msg.is_multipart():
        for part in msg.walk():
            if part.get_content_type() == "text/plain" and not part.get_filename():
                try:
                    return part.get_content()
                except Exception:
                    pass
        for part in msg.walk():
            if part.get_content_type() == "text/html":
                try:
                    return re.sub(r"<[^>]+>", " ", part.get_content())
                except Exception:
                    pass
        return ""
    try:
        return msg.get_content()
    except Exception:
        return ""


def _short(s: str, n: int) -> str:
    s = re.sub(r"\s+", " ", s or "").strip()
    return s if len(s) <= n else s[: n - 1] + "…"


def read_new_mail(mail: "puffs_mail.Mailboxes", since_days: int = 3, limit: int = 25) -> tuple[list[dict], list[str]]:
    """Unread inbox mail from the last few days, every account that can read.
    Never marks anything read (BODY.PEEK). Returns (messages, notes)."""
    out, notes = [], []
    for name, be in (mail.backends.items() if mail else []):
        try:
            if isinstance(be, puffs_mail.GmailImap):
                out += _imap_unread(be, name, since_days, limit)
            elif isinstance(be, puffs_mail.Fastmail):
                out += _jmap_unread(be, name, since_days, limit)
            else:
                notes.append(f"{name}: can only make drafts (no permission to read mail)")
        except Exception as e:
            notes.append(f"{name}: couldn't read mail ({e.__class__.__name__})")
    return out, notes


def _imap_unread(be, account: str, since_days: int, limit: int) -> list[dict]:
    c = be._conn()
    try:
        c.select("INBOX", readonly=True)
        since = (dt.date.today() - dt.timedelta(days=since_days)).strftime("%d-%b-%Y")
        typ, data = c.search(None, "UNSEEN", "SINCE", since)
        nums = (data[0].split() if data and data[0] else [])[-limit:]
        msgs = []
        for n in nums:
            typ, d = c.fetch(n, "(BODY.PEEK[]<0.20000>)")
            raw = next((p[1] for p in d or [] if isinstance(p, tuple)), b"")
            m = email.message_from_bytes(raw, policy=email.policy.default)
            name, addr = email.utils.parseaddr(_hdr(m["From"]))
            when = email.utils.parsedate_to_datetime(m["Date"]) if m["Date"] else None
            msgs.append({"key": "mail:" + (m["Message-ID"] or f"{account}:{n.decode()}").strip(),
                         "account": account, "from_name": name or addr, "from_addr": addr,
                         "subject": _hdr(m["Subject"]), "text": _short(_text_of(m), 1500),
                         "ts": when.timestamp() if when else time.time()})
        return msgs
    finally:
        try:
            c.logout()
        except Exception:
            pass


def _jmap_unread(be, account: str, since_days: int, limit: int) -> list[dict]:
    s = be._session()
    since = (dt.datetime.now(dt.timezone.utc) - dt.timedelta(days=since_days)).strftime("%Y-%m-%dT%H:%M:%SZ")
    mb = be._call(s["api"], [["Mailbox/query", {"accountId": s["acct"], "filter": {"role": "inbox"}}, "m"]])["m"]["ids"]
    if not mb:
        return []
    q = be._call(s["api"], [["Email/query", {"accountId": s["acct"],
                                             "filter": {"inMailbox": mb[0], "notKeyword": "$seen", "after": since},
                                             "sort": [{"property": "receivedAt", "isAscending": False}],
                                             "limit": limit}, "q"]])["q"]["ids"]
    if not q:
        return []
    g = be._call(s["api"], [["Email/get", {"accountId": s["acct"], "ids": q,
                                           "properties": ["from", "subject", "receivedAt", "preview", "messageId"]}, "g"]])["g"]
    msgs = []
    for e in g.get("list", []):
        frm = (e.get("from") or [{}])[0]
        when = dt.datetime.fromisoformat(e["receivedAt"].replace("Z", "+00:00")) if e.get("receivedAt") else None
        msgs.append({"key": "mail:" + ((e.get("messageId") or [e["id"]])[0]), "account": account,
                     "from_name": frm.get("name") or frm.get("email", ""), "from_addr": frm.get("email", ""),
                     "subject": e.get("subject") or "", "text": _short(e.get("preview") or "", 1500),
                     "ts": when.timestamp() if when else time.time()})
    return msgs


def read_todo(files) -> list[dict]:
    for path in TODO_FILES:
        try:
            text = files.read(path)
        except Exception:
            continue
        items = []
        for line in text.splitlines():
            m = re.match(r"\s*[-*]\s*\[ \]\s*(.+)", line)
            if m:
                t = m.group(1).strip()
                items.append({"key": "todo:" + t.lower(), "text": t, "file": path})
        return items
    return []


class OverBudget(Exception):
    """The month's money is used up (puffs_budget): no call to Claude was made."""


class Watcher:
    def __init__(self, cfg: dict, tools=None):
        self.cfg = cfg
        self.tools = tools
        self.lock = threading.RLock()
        self.state = {"settings": {"mail": True, "todo": True, "drafts": True, "every": 15},
                      "items": [], "seen": [], "drafts": [], "last_check": 0, "notes": [],
                      "rules": [], "watches": []}
        try:
            saved = json.loads(STATE_PATH.read_text())
            self.state.update({k: v for k, v in saved.items() if k in self.state})
        except (OSError, ValueError):
            pass
        self._wake = threading.Event()
        # Accept / Decline on an invite: the RSVP on the real event (owner, 22 Dec 5:44 PM: Accept drafted a mail).
        # rsvp(item, "accepted" | "declined") -> True once the calendar took it, False if it couldn't; None: no
        # calendar connection here. Never a draft, never a sent mail. tick: what the Saved tick says after it.
        self.rsvp = None
        self.tick = ""
        self.camera_mute = None   # puffs_cameras sets it: "Stop watching" on a camera alert

    # -------------------------------------------------------------- plumbing
    def _save(self) -> None:
        STATE_PATH.parent.mkdir(parents=True, exist_ok=True)
        tmp = STATE_PATH.with_suffix(".tmp")
        tmp.write_text(json.dumps(self.state, indent=1))
        tmp.chmod(0o600)
        tmp.replace(STATE_PATH)

    def _tools(self):
        if self.tools is None:
            import puffs_tools
            self.tools = puffs_tools.Tools(self.cfg, lambda what, result: None)
        return self.tools

    def _claude(self, system: str, user: str, max_tokens: int = 1500, background: bool = False) -> str:
        """background = the sorting Puffs does on its own (new mail, watch matching): it stops with
        the month's money for extras, and runs on Haiku (owner, 18 Dec 10:29 AM, to fit $5 a month;
        "watch_model" in config.json changes it, "" = the talk model)."""
        import puffs_llm
        budget = getattr(self, "budget", None)
        if budget is not None and not budget.has_money("mail_sort" if background else "asks"):
            raise OverBudget()
        model = (background and self.cfg.get("watch_model", "claude-haiku-5-5")) or self.cfg.get("api_model") or "claude-sonnet-5-5"
        client = puffs_llm.client()
        resp = client.messages.create(model=model, max_tokens=max_tokens,
                                      system=system, messages=[{"role": "user", "content": user}])
        puffs_budget.note(resp)
        return "".join(b.text for b in resp.content if b.type == "text").strip()

    def start(self) -> None:
        threading.Thread(target=self._loop, daemon=True).start()

    def _loop(self) -> None:
        time.sleep(20)   # let the bridge settle first
        while True:
            try:
                self.check()
            except Exception as e:
                log(f"check failed: {e.__class__.__name__}: {e}")
            every = self.state["settings"].get("every", 15)
            self._wake.wait(max(1, int(every)) * 60)
            self._wake.clear()

    # -------------------------------------------------------------- checking
    def check(self) -> None:
        st = self.state["settings"]
        tools = self._tools()
        new, notes = [], []
        seen = set(self.state["seen"])
        if st.get("mail", True):
            msgs, notes = read_new_mail(getattr(tools, "mail", None))
            muted = [str(x).lower() for x in self.state.get("rules", [])]
            new += [m for m in msgs if m["key"] not in seen and not any(
                r and (r in m["from_addr"].lower() or r == m["from_name"].lower()) for r in muted)]
        todos = read_todo(tools.files) if st.get("todo", True) else []
        new += [{**t, "ts": time.time()} for t in todos if t["key"] not in seen]
        # to-do items that were checked off leave the queue
        open_todo = {t["key"] for t in todos}
        with self.lock:
            self.state["items"] = [i for i in self.state["items"]
                                   if not i["key"].startswith("todo:") or i["key"] in open_todo or not st.get("todo", True)]
        picked = self._classify(new) if new else []
        hits = self._match_watches(new) if new else []
        with self.lock:
            byk = {n["key"]: n for n in new}
            for p in picked:
                src = byk.get(p.get("key"))
                if not src or any(i["key"] == src["key"] for i in self.state["items"]):
                    continue
                self.state["items"].append({
                    "id": f"w{int(time.time() * 1000) % 10**9}{len(self.state['items'])}",
                    "key": src["key"], "source": "Mail" if src["key"].startswith("mail:") else "To-do",
                    "title": _short(p.get("title") or src.get("subject") or src.get("text", ""), 40),
                    "question": _short(p.get("question") or "", 160),
                    "to_name": _short(p.get("to_name") or src.get("from_name", ""), 40),
                    "to_addr": p.get("to_addr") or src.get("from_addr", ""),
                    "subject": _short(p.get("subject") or ("Re: " + src.get("subject", "")), 120),
                    "context": _short(json.dumps({k: src.get(k) for k in ("from_name", "subject", "text")}), 1800),
                    "account": src.get("account", ""), "ts": src.get("ts", time.time()),
                    "from_addr": src.get("from_addr", ""), "mail_subject": _short(src.get("subject", ""), 120),
                })
                puffs_ble.nudge("alert")   # a resting keychain hears it over Bluetooth (docs/BLE.md)
            for h in hits:
                src = byk.get(h.get("key"))
                w = self._w(h.get("watch", ""))
                if not src or not w or any(i["key"] == src["key"] for i in self.state["items"]):
                    continue
                self._add_hit(w, src["key"], h.get("title") or src.get("subject") or src.get("text", ""),
                              h.get("question") or "", "Mail" if src["key"].startswith("mail:") else "To-do",
                              json.dumps({k: src.get(k) for k in ("from_name", "subject", "text")}),
                              src.get("from_name", ""), src.get("from_addr", ""), "Re: " + src.get("subject", ""),
                              src.get("account", ""))
            self.state["seen"] = (self.state["seen"] + [n["key"] for n in new])[-500:]
            self.state["last_check"] = time.time()
            self.state["notes"] = notes
            self._save()
        self._check_web()
        log(f"checked: {len(new)} new, {len(picked)} need you, {len(hits)} watch hits, {len(self.state['items'])} waiting"
            + (f" ({'; '.join(notes)})" if notes else ""))

    def _classify(self, new: list[dict]) -> list[dict]:
        rows = []
        for n in new[:30]:
            if n["key"].startswith("mail:"):
                rows.append({"key": n["key"], "kind": "email", "from": f"{n['from_name']} <{n['from_addr']}>",
                             "subject": n["subject"], "text": n["text"][:1200]})
            else:
                rows.append({"key": n["key"], "kind": "to-do", "text": n["text"]})
        try:
            out = self._claude(CLASSIFY, json.dumps(rows, ensure_ascii=False), background=True)
            out = out[out.find("{"): out.rfind("}") + 1]
            return json.loads(out).get("items", [])
        except Exception as e:
            log(f"sorting failed: {e.__class__.__name__}")
            return []

    # -------------------------------------------------------------- the keychain
    @staticmethod
    def alert_type(i: dict) -> str:
        """Which three buttons an alert gets on the keychain (owner, 11 Dec 8:13):
        invite (Decline / Accept), reply (Skip / Draft reply), question (No / Yes),
        todo (Snooze / Done), watch (Stop watching / Got it); each with Ask."""
        q = (i.get("question") or "").lower()
        if "accept on your behalf" in q or "invit" in q and "accept" in q:
            return "invite"
        if i.get("watch") and not i.get("to_addr"):
            return "watch"
        if i.get("source") == "To-do":
            return "todo"
        if "reply" in q and i.get("to_addr"):
            return "reply"
        return "question"

    def tap(self, iid: str, word: str) -> str | None:
        """A button under an alert that needs no writing: done here, with the line
        Puffs says. None: the brain answers it (Accept, Decline, Draft reply, Yes, No)."""
        w = (word or "").strip().lower()
        with self.lock:
            it = self._item(iid)
            if not it:
                return None
            if w in ("skip", "got it"):
                self.state["items"] = [i for i in self.state["items"] if i["id"] != iid]
                self._save()
                return "Okay, cleared."
            if w in ("accept", "decline") and self.alert_type(it) == "invite":
                return self._rsvp_tap(it, "accepted" if w == "accept" else "declined")
            if w == "snooze":
                it["snooze_until"] = time.time() + 3600
                self._save()
                return "Okay, I'll bring it back in an hour."
            if w == "done" and self.alert_type(it) == "todo":
                self.state["items"] = [i for i in self.state["items"] if i["id"] != iid]
                self._save()
                return "Okay, marked done."
            if w == "stop watching" and it.get("camera"):   # a camera alert: quiet cameras for an hour
                self.state["items"] = [i for i in self.state["items"] if not i.get("camera")]
                self._save()
                if self.camera_mute:
                    self.camera_mute()
                return "Okay, no camera alerts for an hour."
            if w == "stop watching":
                wid = it.get("watch", "")
                self.state["items"] = [i for i in self.state["items"] if i["id"] != iid]
                self.state["watches"] = [x for x in self.state["watches"] if x["id"] != wid]
                self._save()
                return "Okay, I've stopped watching it."
        return None

    def _rsvp_tap(self, it: dict, status: str) -> str:
        """An invite's Accept / Decline: the calendar's RSVP, once, or a plain line why not. Lock held."""
        self.tick = ""
        done = None
        if self.rsvp:
            try:
                done = self.rsvp(dict(it), status)
            except Exception as e:   # (a network error: said, never a draft instead)
                log(f"rsvp failed: {e.__class__.__name__}")
                done = False
        word = "Accepted" if status == "accepted" else "Declined"
        if done:
            self.state["items"] = [i for i in self.state["items"] if i["id"] != it["id"]]
            self._save()
            self.tick = word
            return f"{word}. The organizer will see it on the invite."
        if done is None:
            return "I can't answer calendar invites from here yet, so I left it for you. Nothing was drafted."
        return "The calendar didn't take that, so I left the invite for you. Nothing was drafted."

    def summary(self) -> dict:
        with self.lock:
            now = time.time()
            items = [{"id": i["id"], "title": i["title"], "source": i["source"], "question": i["question"],
                      "to": i["to_name"], "age_min": int((now - i["ts"]) / 60),
                      "at": int(i["ts"]),   # the exact time, for the card (age_min alone drifted a minute, 18 Dec)
                      "kind": "hit" if i.get("watch") and not i.get("to_addr") else "", "type": self.alert_type(i),
                      **({"camera": i["camera"]} if i.get("camera") else {})}
                     # newest first (owner, 18 Dec 7:50 AM: new alerts at the top of the stack)
                     for i in sorted(self.state["items"], key=lambda i: -i.get("ts", 0))
                     if i.get("snooze_until", 0) <= now and not i.get("chat_draft")]
            watches = [{"id": w["id"], "title": w["title"], "line": self._w_short(w), "status": self.watch_line(w["id"]),
                        "paused": w["status"] == "paused"}
                       for w in self.state["watches"] if w["status"] in ("active", "paused")]
            drafts = [{"title": d["title"], "to": d["to_name"], "done": d.get("done", False),
                       "age_min": int((now - d["ts"]) / 60)} for d in self.state["drafts"][-10:]][::-1]
            return {"count": len(items), "items": items[:12], "drafts": drafts, "watches": watches[:WATCH_MAX],
                    "settings": self.state["settings"], "last_check_min": int((now - self.state["last_check"]) / 60)
                    if self.state["last_check"] else -1, "notes": self.state["notes"][:3]}

    def _item(self, iid: str) -> dict | None:
        return next((i for i in self.state["items"] if i["id"] == iid), None)

    def answer_no(self, iid: str) -> bool:
        with self.lock:
            n = len(self.state["items"])
            self.state["items"] = [i for i in self.state["items"] if i["id"] != iid]
            self._save()
            return len(self.state["items"]) < n

    def skip(self, iid: str) -> None:
        with self.lock:   # to the back of the queue
            it = self._item(iid)
            if it:
                self.state["items"].remove(it)
                self.state["items"].append(it)
                self._save()

    def adopt_chat_draft(self, d: dict) -> str:
        """An email draft Puffs wrote in a reply (draft_email): reviewed and
        changed on the keychain's draft screen like Watching's (owner, 11 Dec),
        without becoming a Watching card. Changes go through draft_email, so
        the vault note and the mail draft stay one and the same."""
        with self.lock:
            it = next((i for i in self.state["items"] if i.get("chat_draft") == d["name"]), None)
            if not it:
                iid = f"c{int(time.time() * 1000) % 10**9}"
                it = {"id": iid, "key": f"chat:{iid}", "source": "Chat", "question": "", "ts": time.time(),
                      "chat_draft": d["name"]}
                self.state["items"].append(it)
            to = list(d.get("to") or [])
            it.update(title=_short(d.get("subject") or d["name"], 40), to_list=to,
                      to_name=_short(", ".join(to) or "...", 40), subject=_short(d.get("subject") or "", 120),
                      context=_short(json.dumps({"email draft the person asked for": d.get("subject") or d["name"],
                                                 "to": to}), 1800),
                      account=d.get("account") or "", body=d.get("body") or "")
            self._save()
            return it["id"]

    def _save_draft(self, it: dict, body: str) -> None:
        import puffs_tools
        body = puffs_tools.plain_email(body)   # clean email, no Markdown marks
        if it.get("chat_draft"):   # a reply's draft: the same vault note and mail draft, revised in place
            self._tools().t_draft_email(it["chat_draft"], it["subject"], body, to=it.get("to_list") or [],
                                        account=it.get("account") or None)
            it["body"] = body
            return
        mail = self._tools().mail
        if not mail:
            raise puffs_mail.MailError("no mail account set up for drafts")
        acct = it.get("account") if it.get("account") in mail.backends else mail.default
        to = [it["to_addr"]] if it.get("to_addr") else []
        it["draft_id"] = mail.get(acct).save(to, it["subject"], body, it.get("draft_id", ""))
        it["draft_account"] = acct
        it["body"] = body

    def make_draft(self, iid: str) -> dict:
        with self.lock:
            it = self._item(iid)
            if not it:
                raise KeyError(iid)
        if not it.get("body"):
            style = self._tools().email_style()
            body = self._claude(DRAFT + ("\n\nEmail style guide:\n" + style if style else ""),
                                f"Item: {it['context']}\nTo: {it['to_name']}\nSubject: {it['subject']}", 1200)
            with self.lock:
                self._save_draft(it, body)
                self.state["drafts"].append({"id": it["id"], "title": it["title"], "to_name": it["to_name"],
                                             "ts": time.time()})
                self._save()
            log(f"draft saved for {it['title']!r}")
        return {"id": it["id"], "to": it["to_name"], "subject": it["subject"], "body": it["body"]}

    def revise(self, iid: str, said: str) -> dict:
        with self.lock:
            it = self._item(iid)
            if not it or not it.get("body"):
                raise KeyError(iid)
            old = it["body"]
        style = self._tools().email_style()
        body = self._claude(REVISE + ("\n\nEmail style guide:\n" + style if style else ""),
                            f"Draft:\n{old}\n\nChange: {said}", 1200)
        with self.lock:
            self._save_draft(it, body)
            self._save()
        # which words are new (the keychain flashes them)
        ow, nw = old.split(), body.split()
        changed = []
        for tag, i1, i2, j1, j2 in difflib.SequenceMatcher(a=ow, b=nw).get_opcodes():
            if tag in ("replace", "insert"):
                changed += range(j1, j2)
        log(f"draft changed for {it['title']!r} ({len(changed)} words)")
        return {"id": iid, "to": it["to_name"], "subject": it["subject"], "body": body, "changed": changed[:200]}

    def understand(self, iid: str, said: str, in_draft: bool) -> dict:
        """What did they mean? One quick Claude call (plain yes/no skip it).
        Acts on context (handled, snooze, rule) without touching the draft."""
        with self.lock:
            it = self._item(iid)
            if not it:
                raise KeyError(iid)
        w = said.lower().strip(" .!?")
        if not in_draft and re.fullmatch(r"(yes|yeah|yep|sure|ok|okay|yes please|go ahead|do it)", w):
            out = {"intent": "yes"}
        elif not in_draft and re.fullmatch(r"(no|nope|nah|no thanks|not now|skip)", w):
            out = {"intent": "no"}
        else:
            try:
                draft = (it.get("body") or "") if in_draft else ""
                raw = self._claude(UNDERSTAND, json.dumps({"item": it["context"], "question": it["question"],
                                                           "draft_open": in_draft, "draft": draft[:3000],
                                                           "they_said": said}), 400)
                out = json.loads(raw[raw.find("{"): raw.rfind("}") + 1])
            except Exception as e:
                log(f"understanding failed: {e.__class__.__name__}")
                out = {"intent": "unclear"}
        intent = out.get("intent", "unclear")
        log(f"heard {said!r} -> {intent}")
        if it.get("chat_draft") and intent in ("no", "snooze", "rule"):
            # a draft they asked for: "I don't want ..." is a change to it, not "skip this"
            # (owner, 11 Dec: "I don't want you to ..." closed the draft)
            intent = "edit"
            out = {"intent": "edit", "say": "Updated."}
        if it.get("chat_draft") and in_draft and intent == "yes":
            intent = "handled"   # "looks good, save it": done (owner, 11 Dec: it kept listening)
        if it.get("chat_draft") and intent == "handled":
            # a draft they asked for: nothing to mark or mute, and it's never deleted
            with self.lock:
                self.state["items"] = [i for i in self.state["items"] if i["id"] != iid]
                self._save()
            it["say"] = "Okay, it's in your drafts."
            return {"intent": "handled", "say": it["say"]}
        if intent == "handled":
            self._drop(iid, delete_draft=True)
            out.setdefault("say", "Got it, marked as handled.")
        elif intent == "no":
            self._drop(iid, delete_draft=False)
        elif intent == "snooze":
            hours = out.get("snooze_hours") or 18
            with self.lock:
                it["snooze_until"] = time.time() + float(hours) * 3600
                self._save()
            out.setdefault("say", "Okay, I'll bring it up later.")
        elif intent == "rule":
            who = (out.get("rule_from") or it.get("to_addr") or "").strip().lower()
            with self.lock:
                if who and who not in self.state["rules"]:
                    self.state["rules"].append(who)
                self._save()
            self._drop(iid, delete_draft=True)
            out.setdefault("say", "Got it, I won't flag those again.")
        elif intent == "unclear":
            out.setdefault("say", "Sorry, I didn't get that.")
        elif intent == "edit":
            out.setdefault("say", "Updated.")
        elif intent == "question":   # answered, nothing changed
            out.setdefault("say", "I'm not sure.")
        it["say"] = _short(out.get("say") or "", 700 if intent == "question" else 100)
        return {"intent": intent, "say": it["say"]}

    def _drop(self, iid: str, delete_draft: bool) -> None:
        with self.lock:
            it = self._item(iid)
            if not it:
                return
            if delete_draft and it.get("draft_id"):   # only drafts Puffs made
                try:
                    self._tools().mail.get(it["draft_account"]).delete(it["draft_id"])
                    self.state["drafts"] = [d for d in self.state["drafts"] if d["id"] != iid]
                    log(f"unused draft removed for {it['title']!r}")
                except Exception as e:
                    log(f"couldn't remove the draft: {e.__class__.__name__}")
            # it stays out of the queue: its key is in "seen"
            self.state["items"] = [i for i in self.state["items"] if i["id"] != iid]
            self._save()

    def line(self, iid: str) -> str:
        it = self._item(iid) or self._w(iid)
        return (it or {}).get("say", "")

    def done(self, iid: str) -> None:
        with self.lock:
            for d in self.state["drafts"]:
                if d["id"] == iid:
                    d["done"] = True
            self.state["items"] = [i for i in self.state["items"] if i["id"] != iid]
            self._save()

    # -------------------------------------------------------------- your watches
    def _w(self, wid: str) -> dict | None:
        return next((w for w in self.state["watches"] if w["id"] == wid), None)

    def _w_short(self, w: dict) -> str:
        """The grey line under a watch in the list: "Web · $39.99 this morning"."""
        src = SOURCE_LABEL.get(w["source"], "Watch")
        return _short(f"{src} · {w.get('latest') or 'nothing yet'}", 80)

    def watch_line(self, wid: str) -> str:
        """What the pal says when you tap a watch, ending with its question."""
        w = self._w(wid)
        if not w:
            return ""
        if w["status"] == "proposed":
            return w.get("plan", "")
        how = {"15min": "with your mail", "hourly": "every hour", "daily": "every morning"}.get(w["every"], "")
        if w["source"] == "todo":
            how = "on your to-do list"
        latest = w.get("latest") or "Nothing yet"
        return _short(f"{latest.rstrip('.')}. I'll keep checking {how}. Stop watching it?", 160)

    def propose(self, title: str, source: str, what: str, every: str = "", until: str = "",
                once: bool = True, plan: str = "") -> dict:
        source = source if source in SOURCE_LABEL else "web"
        every = every if every in WATCH_EVERY else ("daily" if source == "web" else "15min")
        if source != "web":
            every = "15min"   # mail and to-do go with the regular check
        with self.lock:
            active = [w for w in self.state["watches"] if w["status"] == "active"]
            if len(active) >= WATCH_MAX:
                raise ValueError(f"already watching {WATCH_MAX} things; stop one first")
            # one proposal at a time: an unanswered one is replaced
            self.state["watches"] = [w for w in self.state["watches"] if w["status"] != "proposed"]
            w = {"id": f"v{int(time.time() * 1000) % 10**9}", "title": _short(title or what, 32),
                 "source": source, "what": _short(what, 400), "every": every,
                 "until": until if re.fullmatch(r"\d{4}-\d{2}-\d{2}", until or "") else "",
                 "once": bool(once), "status": "proposed", "created": time.time(), "last_run": 0,
                 "latest": "", "reported": [],
                 "plan": _short(plan or f"I'll keep an eye on {title or what}. Watch it?", 160)}
            self.state["watches"].append(w)
            self._save()
        log(f"watch proposed: {w['title']!r} ({source}, {every})")
        return w

    def confirm(self, wid: str, every: str = "") -> bool:
        with self.lock:
            w = self._w(wid)
            if not w:
                return False
            if every in WATCH_EVERY and w["source"] == "web":
                w["every"] = every
            w["status"] = "active"
            self._save()
        log(f"watching: {w['title']!r}")
        self._wake.set()   # a first look now
        return True

    def stop(self, wid: str) -> bool:
        with self.lock:
            n = len(self.state["watches"])
            self.state["watches"] = [w for w in self.state["watches"] if w["id"] != wid]
            self._save()
        log(f"watch stopped: {wid}")
        return len(self.state["watches"]) < n

    def alerts_for_brain(self) -> tuple[str, set]:
        """Alerts waiting on the person, for the chat (owner, 11 Dec: all conversation in one
        chat). Returns (text for the brain, addresses a reply may go to)."""
        now = time.time()
        with self.lock:
            items = [dict(i) for i in self.state["items"]
                     if not i.get("chat_draft") and i.get("snooze_until", 0) <= now]
            shown = self.state.get("chat_shown") or {}
        if not items:
            return "", set()
        addrs, parts = set(), []
        for i in items[:8]:
            if i.get("to_addr"):
                addrs.add(i["to_addr"].lower())
            just = shown.get("id") == i["id"] and now - shown.get("at", 0) < 600
            parts.append(f"- {i['id']}{' (JUST SHOWN in the chat: a bare yes/no/change answers THIS one)' if just else ''}: "
                         f"asked \"{i['question']}\"; about: {_short(i.get('context') or i['title'], 600)}"
                         + (f"; reply to {i.get('to_name') or ''} <{i['to_addr']}>, subject \"{i.get('subject') or ''}\""
                            if i.get("to_addr") else ""))
        return ("Alerts waiting on the user (they arrive in this chat as your messages with No and Yes):\n"
                + "\n".join(parts) + "\nA yes to a mail alert: write the reply with draft_email in their voice "
                "(the draft then shows here for changes; nothing is ever sent), then alert_done(id). For an "
                "invitation, never draft anything: Accept and Decline answer the calendar event themselves (the "
                "buttons under it); a spoken yes to one means they should tap Accept. Draft reply means yes. A no, or 'handled': alert_done(id) and a short "
                "'Okay.' Never answer an alert they didn't mean.", addrs)

    def about_alert(self, iid: str) -> str:
        """What a question asked with Ask under an alert is about (owner, 11 Dec 9:36: "who is
        Sam?" got "I'm not sure"): the alert's own words and details, for the brain."""
        with self.lock:
            it = self._item(iid)
            it = dict(it) if it else None
        if not it:
            return ""
        who = f"; from {it.get('to_name') or ''} <{it['to_addr']}>" if it.get("to_addr") else ""
        return (f"(asked about the alert {iid}, which said \"{it['question']}\"; details: "
                f"{_short(it.get('context') or it['title'], 600)}{who}. Answer from these details.)")

    def mark_chat_shown(self, iid: str) -> None:
        with self.lock:
            self.state["chat_shown"] = {"id": iid, "at": time.time()}

    def pause(self, wid: str, on: bool) -> bool:
        """Pause or resume a watch from the Watching app (owner, 11 Dec 6:18): a paused
        watch keeps its place in the list but isn't checked."""
        with self.lock:
            w = self._w(wid)
            if not w or w["status"] not in ("active", "paused"):
                return False
            w["status"] = "paused" if on else "active"
            self._save()
        log(f"watch {'paused' if on else 'resumed'}: {wid}")
        return True

    def list_for_brain(self, skip: tuple = ()) -> str:
        """skip: sources left out (a live call doesn't get the mail ones without the owner's yes)."""
        with self.lock:
            ws = [w for w in self.state["watches"] if w["source"] not in skip]
        if not ws:
            return ""
        parts = []
        for w in ws:
            parts.append(f"{w['id']} [{w['status']}] {w['title']} ({w['source']}, {w['every']}"
                         f"{', until ' + w['until'] if w['until'] else ''}): {w.get('latest') or 'nothing yet'}")
        return "Your watches (ids for confirm/cancel/stop_watch): " + "; ".join(parts)

    def add_camera_alert(self, eid: str, where: str, line: str, clip: bool = False, sub: str = "", place: str = "",
                         at: float | None = None) -> None:
        """A camera saw something worth telling you (puffs_cameras): it joins Waiting on you
        as a "watch" alert (Stop watching / Got it), newest camera alert per camera only.
        The card (owner, 18 Dec 7:08 AM, camera-card-v2.png): what happened, then where."""
        with self.lock:
            src = _short(place or where, 24) or "Camera"   # "Driveway", not "1. Driveway camera"
            self.state["items"] = [i for i in self.state["items"]
                                   if not (i.get("camera") and i.get("camera_where", i["source"]) == where)]
            self.state["items"].append({
                "id": f"{eid}"[:20], "key": f"camera:{eid}", "source": src, "title": _short(line, 40),
                "question": _short(sub or line, 160), "to_name": "", "to_addr": "", "subject": "", "context": "",
                "account": "", "ts": at or time.time(),   # at: Nest's own event time, the time the card shows
                "watch": "camera", "camera": eid, "clip": clip, "camera_where": where})
            self._save()
        log(f"camera alert: {where}: {line}")

    def remove_camera_alert(self, eid: str) -> None:
        """An alert sent early (Google's words) that turned out to be skipped (family, muted, nothing)."""
        with self.lock:
            n = len(self.state["items"])
            self.state["items"] = [i for i in self.state["items"] if i.get("camera") != eid]
            if len(self.state["items"]) != n:
                self._save()

    def add_notice(self, key: str, source: str, title: str, sub: str) -> None:
        """A plain note from the Mac itself (e.g. the weekly package check): one per key, newest wins."""
        with self.lock:
            self.state["items"] = [i for i in self.state["items"] if i.get("key") != f"notice:{key}"]
            self.state["items"].append({
                "id": f"n{int(time.time()) % 10**8}", "key": f"notice:{key}", "source": _short(source, 24),
                "title": _short(title, 40), "question": _short(sub, 160), "to_name": "", "to_addr": "", "subject": "",
                "context": "", "account": "", "ts": time.time(), "watch": "notice"})
            self._save()
        log(f"notice: {source}: {title}")

    def _add_hit(self, w: dict, key: str, title: str, question: str, source: str, context: str,
                 to_name: str = "", to_addr: str = "", subject: str = "", account: str = "", action: str = "") -> None:
        """A watch found something: it joins Waiting on you (lock held)."""
        self.state["items"].append({
            "id": f"w{int(time.time() * 1000) % 10**9}{len(self.state['items'])}", "key": key,
            "source": source, "title": _short(title, 40), "question": _short(question, 160),
            "to_name": _short(to_name, 40), "to_addr": to_addr, "subject": _short(subject, 120),
            "context": _short(context, 1800), "account": account, "ts": time.time(),
            "watch": w["id"], "action": _short(action, 300)})
        w["latest"] = _short(title, 36)
        puffs_ble.nudge("alert")
        if w.get("once"):
            w["status"] = "done"
            self.state["watches"] = [x for x in self.state["watches"] if x is not w]
        log(f"watch hit: {w['title']!r} -> {title!r}")

    def _expire(self) -> None:
        today = dt.date.today().isoformat()
        with self.lock:
            keep = [w for w in self.state["watches"] if not (w["until"] and w["until"] < today)]
            if len(keep) != len(self.state["watches"]):
                self.state["watches"] = keep
                self._save()

    def _match_watches(self, new: list[dict]) -> list[dict]:
        self._expire()
        with self.lock:
            ws = [w for w in self.state["watches"] if w["status"] == "active" and w["source"] in ("mail", "todo")
                  and not w["id"].startswith("test")]   # [TEST] watches (tools/seed_test_watches.py) never run
        if not ws:
            return []
        rows = []
        for n in new[:30]:
            if n["key"].startswith("mail:"):
                rows.append({"key": n["key"], "kind": "email", "from": f"{n['from_name']} <{n['from_addr']}>",
                             "subject": n["subject"], "text": n["text"][:800]})
            else:
                rows.append({"key": n["key"], "kind": "to-do", "text": n["text"]})
        try:
            out = self._claude(MATCH, json.dumps({"watches": [{"id": w["id"], "source": w["source"], "what": w["what"]}
                                                              for w in ws], "items": rows}, ensure_ascii=False), 800, background=True)
            matches = json.loads(out[out.find("{"): out.rfind("}") + 1]).get("matches", [])
        except Exception as e:
            log(f"watch matching failed: {e.__class__.__name__}")
            return []
        with self.lock:
            for w in ws:
                w["last_run"] = time.time()
        return matches

    def _check_web(self) -> None:
        self._expire()
        now = time.time()
        with self.lock:
            due = [w for w in self.state["watches"] if w["status"] == "active" and w["source"] == "web"
                   and not w["id"].startswith("test")
                   and now - w.get("last_run", 0) >= WATCH_EVERY.get(w["every"], 1440) * 60 - 120]
        for w in due:
            budget = getattr(self, "budget", None)   # the day's ceiling (puffs_budget; audit, 18 Dec)
            if budget is not None and not budget.take("web_checks"):
                break   # the rest wait for tomorrow; mail and to-do checks carry on
            try:
                res = self._web_check(w)
            except Exception as e:
                log(f"web watch {w['title']!r} failed: {e.__class__.__name__}: {e}")
                continue
            with self.lock:
                w["last_run"] = time.time()
                stamp = {"15min": "", "hourly": " at " + dt.datetime.now().strftime("%-I %p").lower(),
                         "daily": " this morning" if dt.datetime.now().hour < 12 else " today"}.get(w["every"], "")
                if res.get("latest"):
                    w["latest"] = _short(str(res["latest"]), 30) + stamp
                if res.get("hit") and res.get("question"):
                    key = f"watch:{w['id']}:{_short(str(res.get('latest', '')), 40)}"
                    if key not in w["reported"]:
                        w["reported"] = (w["reported"] + [key])[-20:]
                        self._add_hit(w, key, res.get("title") or w["title"], res["question"], "Web",
                                      json.dumps({"watch": w["what"], "found": res.get("latest")}),
                                      action=res.get("action") or "")
                self._save()
            log(f"web watch {w['title']!r}: {w.get('latest')!r}{' (hit)' if res.get('hit') else ''}")

    def _web_check(self, w: dict) -> dict:
        import puffs_llm
        client = puffs_llm.client()
        msgs = [{"role": "user", "content": json.dumps({"watch": w["what"], "today": dt.date.today().isoformat(),
                                                        "last_time": w.get("latest", ""),
                                                        "reported": w.get("reported", [])[-5:]})}]
        tools = [{"type": "web_search_20260318", "name": "web_search", "max_uses": 2}]
        loc = self.cfg.get("location")
        if loc:
            tools[0]["user_location"] = {"type": "approximate",
                                         **{k: v for k, v in loc.items() if k in ("city", "region", "country", "timezone")}}
        for _ in range(4):
            resp = client.messages.create(model=self.cfg.get("api_model") or "claude-sonnet-5-5", max_tokens=1200,
                                          system=WEB_CHECK, messages=msgs, tools=tools)
            puffs_budget.note(resp)
            if resp.stop_reason == "pause_turn":
                msgs.append({"role": "assistant", "content": resp.content})
                continue
            break
        text = "".join(b.text for b in resp.content if b.type == "text")
        return json.loads(text[text.find("{"): text.rfind("}") + 1])

    def act_yes(self, iid: str) -> None:
        """Yes on a watch hit: do the one safe step it offered (a list, a note,
        a draft), in the background. Never buys, orders or sends."""
        with self.lock:
            it = self._item(iid)
            if not it:
                raise KeyError(iid)
            action = it.get("action") or it.get("question", "")
            self.state["items"] = [i for i in self.state["items"] if i["id"] != iid]
            self._save()

        def run():
            try:
                import puffs_llm
                tools = self._tools()
                defs = [d for d in tools.definitions() if d.get("name") in ("list_add", "vault_append", "list_read",
                                                                             "draft_email")]
                msgs = [{"role": "user", "content": f"Do this now for the user: {action}"}]
                client = puffs_llm.client()
                for _ in range(4):
                    resp = client.messages.create(model=self.cfg.get("api_model") or "claude-sonnet-5-5",
                                                  max_tokens=800, messages=msgs, tools=defs,
                                                  system="Do the one step with the tools. Never buy, order, pay or "
                                                         "send anything. Reply with one short line when done.")
                    puffs_budget.note(resp)
                    msgs.append({"role": "assistant", "content": resp.content})
                    calls = [b for b in resp.content if b.type == "tool_use"]
                    if not calls:
                        break
                    msgs.append({"role": "user", "content": [
                        {"type": "tool_result", "tool_use_id": c.id, "content": tools.run(c.name, c.input)[0]}
                        for c in calls]})
                log(f"watch yes: {action[:80]!r} done")
            except Exception as e:
                log(f"watch yes failed: {e.__class__.__name__}: {e}")
        threading.Thread(target=run, daemon=True).start()

    def plan_new(self, said: str) -> dict:
        """+ New watch: what they said becomes a proposal (or a short reply)."""
        raw = self._claude(PLAN_NEW + f"\nToday is {dt.date.today().isoformat()}.", said, 500)
        p = json.loads(raw[raw.find("{"): raw.rfind("}") + 1])
        if p.get("none"):
            return {"intent": "unclear", "say": _short(p.get("say") or "Sorry, what should I keep an eye on?", 120)}
        w = self.propose(p.get("title", ""), p.get("source", "web"), p.get("what", said), p.get("every", ""),
                         p.get("until", ""), bool(p.get("once", True)), p.get("plan", ""))
        w["say"] = w["plan"]
        return {"intent": "proposed", "watch": w["id"], "plan": w["plan"], "say": w["plan"]}

    def answer_watch(self, wid: str, said: str) -> dict:
        """Voice on a proposed or running watch: yes, no, or a change."""
        w = self._w(wid)
        if not w:
            raise KeyError(wid)
        t = said.lower().strip(" .!?")
        proposed = w["status"] == "proposed"
        if re.fullmatch(r"(yes|yeah|yep|sure|ok|okay|yes please|go ahead|do it|watch it|keep|keep it|keep watching)", t):
            out = {"intent": "yes"}
        elif re.fullmatch(r"(no|nope|nah|no thanks|cancel|stop|stop it|stop watching|never mind)", t):
            out = {"intent": "no"}
        else:
            try:
                raw = self._claude(WATCH_ANSWER, json.dumps({"watch": {k: w[k] for k in ("title", "what", "every", "until")},
                                                             "state": w["status"], "they_said": said,
                                                             "today": dt.date.today().isoformat()}), 400)
                out = json.loads(raw[raw.find("{"): raw.rfind("}") + 1])
            except Exception as e:
                log(f"watch answer not understood: {e.__class__.__name__}")
                out = {"intent": "unclear"}
        intent = out.get("intent", "unclear")
        with self.lock:
            if out.get("every") in WATCH_EVERY and w["source"] == "web":
                w["every"] = out["every"]
            if out.get("until") and re.fullmatch(r"\d{4}-\d{2}-\d{2}", out["until"]):
                w["until"] = out["until"]
            if intent == "change":
                if proposed:
                    w["plan"] = _short(out.get("plan") or w["plan"], 160)
                    intent = "proposed"
                    out["say"] = w["plan"]
                else:
                    intent = "yes"   # running: changed and kept
                    out.setdefault("say", "Okay, changed.")
            self._save()
        w["say"] = _short(out.get("say") or {"yes": "", "no": "", "unclear": "Sorry, I didn't get that."}.get(intent, ""), 160)
        log(f"watch {wid}: heard {said!r} -> {intent}")
        res = {"intent": intent, "say": w["say"]}
        if intent == "proposed":
            res.update({"watch": wid, "plan": w["plan"]})
        return res

    def set_settings(self, new: dict) -> dict:
        with self.lock:
            s = self.state["settings"]
            for k in ("mail", "todo", "drafts"):
                if k in new:
                    s[k] = bool(new[k])
            if new.get("every") in EVERY_CHOICES:
                s["every"] = new["every"]
            self._save()
        self._wake.set()   # check now with the new settings
        return s
