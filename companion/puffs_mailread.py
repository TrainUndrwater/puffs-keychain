"""Reading mail for Puffs, strictly read-only.

Search and read across every account that can read (Fastmail over JMAP,
Gmail over IMAP with an app password). Nothing here sends, marks read,
moves, flags or deletes: IMAP folders are opened read-only and bodies are
fetched with BODY.PEEK; JMAP only uses Mailbox/query, Email/query and
Email/get.

Message ids are "<account>|<id>" so mail_read knows where to look.
"""
from __future__ import annotations

import datetime as dt
import email
import email.policy
import email.utils
import re
from concurrent.futures import ThreadPoolExecutor

import puffs_mail
from puffs_watch import _hdr, _short

MAX_HITS = 12


def _imap_quote(s: str) -> str:
    return '"' + s.replace("\\", "").replace('"', "") + '"'


def search(mail: "puffs_mail.Mailboxes", query: str = "", days: int = 7, account: str = "",
           unread_only: bool = False, limit: int = MAX_HITS) -> tuple[list[dict], list[str]]:
    """Newest first: [{id, account, from, subject, date, snippet, unread}], notes."""
    days = max(1, min(int(days or 7), 365))
    names = [mail.resolve(account)] if account else list(mail.backends)
    out, notes = [], []

    def one(name):   # every account at once: a voice answer can't wait for them in turn
        be = mail.get(name)
        try:
            if isinstance(be, puffs_mail.GmailImap):
                return _imap_search(be, name, query, days, unread_only, limit), None
            if isinstance(be, puffs_mail.Fastmail):
                return _jmap_search(be, name, query, days, unread_only, limit), None
            return [], f"{name}: can only make drafts, not read mail"
        except Exception as e:
            return [], f"{name}: couldn't read mail ({e.__class__.__name__})"
    with ThreadPoolExecutor(max_workers=max(1, len(names))) as pool:
        for hits, note in pool.map(one, names):
            out += hits
            if note:
                notes.append(note)
    out.sort(key=lambda m: m["ts"], reverse=True)
    for m in out:
        m["date"] = dt.datetime.fromtimestamp(m.pop("ts")).astimezone().strftime("%a %-d %b %-I:%M %p")
    return out[:limit], notes


def read(mail: "puffs_mail.Mailboxes", mid: str) -> dict:
    name, _, rid = mid.partition("|")
    if name not in mail.backends or not rid:
        raise puffs_mail.MailError("unknown message id; search first")
    be = mail.get(name)
    if isinstance(be, puffs_mail.GmailImap):
        return _imap_read(be, name, rid)
    if isinstance(be, puffs_mail.Fastmail):
        return _jmap_read(be, name, rid)
    raise puffs_mail.MailError(f"{name} can only make drafts, not read mail")


# ------------------------------------------------------------------ Gmail (IMAP)
def _imap_all_mail(c) -> str:
    typ, rows = c.list()
    for r in rows or []:
        line = r.decode(errors="replace")
        if "\\All" in line:
            return line.rsplit(' "/" ', 1)[-1].strip()
    return "INBOX"


def _imap_search(be, account, query, days, unread_only, limit):
    c = be._conn()
    try:
        c.select(_imap_all_mail(c), readonly=True)
        raw = f"newer_than:{days}d" + (" is:unread" if unread_only else "") + " -in:drafts -in:sent"
        if query.strip():
            raw = query.strip() + " " + raw
        typ, data = c.uid("SEARCH", "X-GM-RAW", _imap_quote(raw))
        uids = (data[0].split() if data and data[0] else [])[-limit:]
        msgs = []
        if not uids:
            return msgs
        typ, d = c.uid("FETCH", b",".join(uids).decode(),
                       "(FLAGS BODY.PEEK[HEADER.FIELDS (FROM SUBJECT DATE)] BODY.PEEK[TEXT]<0.600>)")
        cur = {}
        for part in d or []:
            if not isinstance(part, tuple):
                continue
            meta = part[0].decode(errors="replace")
            uid = re.search(r"UID (\d+)", meta)
            if uid:
                cur = next((m for m in msgs if m["_uid"] == uid.group(1)), None)
                if cur is None:
                    cur = {"_uid": uid.group(1), "unread": "\\Seen" not in meta}
                    msgs.append(cur)
            if "HEADER" in meta:
                h = email.message_from_bytes(part[1], policy=email.policy.default)
                name, addr = email.utils.parseaddr(_hdr(h["From"]))
                when = email.utils.parsedate_to_datetime(h["Date"]) if h["Date"] else None
                cur.update({"from": f"{name} <{addr}>" if name else addr, "subject": _hdr(h["Subject"]),
                            "ts": when.timestamp() if when else 0})
            elif "TEXT" in meta:
                cur["snippet"] = _short(re.sub(r"<[^>]+>|=\r?\n", " ", part[1].decode(errors="replace")), 200)
        return [{"id": f"{account}|{m['_uid']}", "account": account, "from": m.get("from", ""),
                 "subject": m.get("subject", ""), "snippet": m.get("snippet", ""), "unread": m["unread"],
                 "ts": m.get("ts", 0)} for m in msgs]
    finally:
        try:
            c.logout()
        except Exception:
            pass


def _imap_read(be, account, uid):
    if not uid.isdigit():
        raise puffs_mail.MailError("bad message id")
    c = be._conn()
    try:
        c.select(_imap_all_mail(c), readonly=True)
        typ, d = c.uid("FETCH", uid, "(BODY.PEEK[]<0.60000>)")
        raw = next((p[1] for p in d or [] if isinstance(p, tuple)), b"")
        if not raw:
            raise puffs_mail.MailError("that message is gone")
        return _message(account, email.message_from_bytes(raw, policy=email.policy.default))
    finally:
        try:
            c.logout()
        except Exception:
            pass


def _body(m) -> str:
    """The plain text part, or the HTML one as text when the plain part is empty
    (school newsletters often send a blank text/plain)."""
    plain, html = "", ""
    for part in (m.walk() if m.is_multipart() else [m]):
        if part.get_filename():
            continue
        try:
            if part.get_content_type() == "text/plain" and not plain.strip():
                plain = part.get_content()
            elif part.get_content_type() == "text/html" and not html:
                html = part.get_content()
        except Exception:
            pass
    if len(plain.strip()) >= 40 or not html:
        return plain
    html = re.sub(r"(?is)<(style|script|head)[^>]*>.*?</\1>", " ", html)
    html = re.sub(r"(?i)<br\s*/?>|</p>|</div>|</tr>|</li>", "\n", html)
    import html as h
    return h.unescape(re.sub(r"<[^>]+>", " ", html))


def _message(account, m) -> dict:
    name, addr = email.utils.parseaddr(_hdr(m["From"]))
    return {"account": account, "from": f"{name} <{addr}>" if name else addr, "to": _hdr(m["To"]),
            "date": _hdr(m["Date"]), "subject": _hdr(m["Subject"]), "text": _short(_body(m), 8000),
            "attachments": [p.get_filename() for p in m.walk() if p.get_filename()][:10]}


# ------------------------------------------------------------------ Fastmail (JMAP)
def _jmap_search(be, account, query, days, unread_only, limit):
    s = be._session()
    since = (dt.datetime.now(dt.timezone.utc) - dt.timedelta(days=days)).strftime("%Y-%m-%dT%H:%M:%SZ")
    roles = be._call(s["api"], [["Mailbox/get", {"accountId": s["acct"], "properties": ["role"]}, "m"]])["m"]["list"]
    skip = [m["id"] for m in roles if m.get("role") in ("drafts", "sent", "trash", "junk")]
    f = {"after": since}
    if skip:
        f["inMailboxOtherThan"] = skip
    if query.strip():
        f["text"] = query.strip()
    if unread_only:
        f["notKeyword"] = "$seen"
    q = be._call(s["api"], [["Email/query", {"accountId": s["acct"], "filter": f, "limit": limit,
                                             "sort": [{"property": "receivedAt", "isAscending": False}]}, "q"]])["q"]["ids"]
    if not q:
        return []
    g = be._call(s["api"], [["Email/get", {"accountId": s["acct"], "ids": q,
                                           "properties": ["from", "subject", "receivedAt", "preview", "keywords"]}, "g"]])["g"]
    out = []
    for e in g.get("list", []):
        frm = (e.get("from") or [{}])[0]
        when = dt.datetime.fromisoformat(e["receivedAt"].replace("Z", "+00:00")) if e.get("receivedAt") else None
        out.append({"id": f"{account}|{e['id']}", "account": account,
                    "from": f"{frm.get('name')} <{frm.get('email', '')}>" if frm.get("name") else frm.get("email", ""),
                    "subject": e.get("subject") or "", "snippet": _short(e.get("preview") or "", 200),
                    "unread": not (e.get("keywords") or {}).get("$seen"), "ts": when.timestamp() if when else 0})
    return out


def _jmap_read(be, account, eid):
    s = be._session()
    g = be._call(s["api"], [["Email/get", {"accountId": s["acct"], "ids": [eid], "fetchTextBodyValues": True,
                                           "maxBodyValueBytes": 60000,
                                           "properties": ["from", "to", "subject", "receivedAt", "textBody",
                                                          "bodyValues", "attachments"]}, "g"]])["g"]
    if not g.get("list"):
        raise puffs_mail.MailError("that message is gone")
    e = g["list"][0]
    text = "\n".join((e.get("bodyValues") or {}).get(p["partId"], {}).get("value", "") for p in e.get("textBody") or [])
    frm = (e.get("from") or [{}])[0]
    return {"account": account, "from": f"{frm.get('name')} <{frm.get('email', '')}>" if frm.get("name") else frm.get("email", ""),
            "to": ", ".join(t.get("email", "") for t in e.get("to") or []), "date": e.get("receivedAt", ""),
            "subject": e.get("subject") or "", "text": _short(re.sub(r"<[^>]+>", " ", text), 8000),
            "attachments": [a.get("name") for a in e.get("attachments") or [] if a.get("name")][:10]}
