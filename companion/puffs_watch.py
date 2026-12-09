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
import time
from pathlib import Path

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
  "title": a 2-5 word label, e.g. "Dana · Friday dinner"
  "to_name": who the email would go to (first name is fine), "to_addr": their address if known
  "subject": the draft's subject ("Re: ..." for replies)
Answer with JSON only: {"items": [{"key": "<the item's key>", "question": ..., "title": ...,
"to_name": ..., "to_addr": ..., "subject": ...}, ...]} listing ONLY the items that need them."""

DRAFT = """Write the email draft for this item, in the person's voice. Short and natural.
Follow the email style guide below exactly if there is one. Plain text only, no subject line,
no placeholders like [Name] unless something is truly unknown. Answer with the body only."""

REVISE = """Here is an email draft and what the person said to change about it. Apply the change and
keep everything else as it was. Follow the email style guide if there is one. Plain text only.
Answer with the full new body only."""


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


class Watcher:
    def __init__(self, cfg: dict, tools=None):
        self.cfg = cfg
        self.tools = tools
        self.lock = threading.RLock()
        self.state = {"settings": {"mail": True, "todo": True, "drafts": True, "every": 15},
                      "items": [], "seen": [], "drafts": [], "last_check": 0, "notes": []}
        try:
            saved = json.loads(STATE_PATH.read_text())
            self.state.update({k: v for k, v in saved.items() if k in self.state})
        except (OSError, ValueError):
            pass
        self._wake = threading.Event()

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

    def _claude(self, system: str, user: str, max_tokens: int = 1500) -> str:
        import anthropic
        client = anthropic.Anthropic()
        resp = client.messages.create(model=self.cfg.get("api_model") or "claude-sonnet-5-5", max_tokens=max_tokens,
                                      system=system, messages=[{"role": "user", "content": user}])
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
            new += [m for m in msgs if m["key"] not in seen]
        todos = read_todo(tools.files) if st.get("todo", True) else []
        new += [{**t, "ts": time.time()} for t in todos if t["key"] not in seen]
        # to-do items that were checked off leave the queue
        open_todo = {t["key"] for t in todos}
        with self.lock:
            self.state["items"] = [i for i in self.state["items"]
                                   if not i["key"].startswith("todo:") or i["key"] in open_todo or not st.get("todo", True)]
        picked = self._classify(new) if new else []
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
                })
            self.state["seen"] = (self.state["seen"] + [n["key"] for n in new])[-500:]
            self.state["last_check"] = time.time()
            self.state["notes"] = notes
            self._save()
        log(f"checked: {len(new)} new, {len(picked)} need you, {len(self.state['items'])} waiting"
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
            out = self._claude(CLASSIFY, json.dumps(rows, ensure_ascii=False))
            out = out[out.find("{"): out.rfind("}") + 1]
            return json.loads(out).get("items", [])
        except Exception as e:
            log(f"sorting failed: {e.__class__.__name__}")
            return []

    # -------------------------------------------------------------- the keychain
    def summary(self) -> dict:
        with self.lock:
            now = time.time()
            items = [{"id": i["id"], "title": i["title"], "source": i["source"], "question": i["question"],
                      "to": i["to_name"], "age_min": int((now - i["ts"]) / 60)} for i in self.state["items"]]
            drafts = [{"title": d["title"], "to": d["to_name"], "done": d.get("done", False),
                       "age_min": int((now - d["ts"]) / 60)} for d in self.state["drafts"][-10:]][::-1]
            return {"count": len(items), "items": items[:12], "drafts": drafts,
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

    def _save_draft(self, it: dict, body: str) -> None:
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

    def done(self, iid: str) -> None:
        with self.lock:
            for d in self.state["drafts"]:
                if d["id"] == iid:
                    d["done"] = True
            self.state["items"] = [i for i in self.state["items"] if i["id"] != iid]
            self._save()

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
