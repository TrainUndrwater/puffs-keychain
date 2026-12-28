"""Accept / Decline on a calendar invite, answered on the real event in Fastmail (owner, 22 Dec 10:15 PM: the
decision card, "Fastmail"; 5:44 PM: "Accepting a calendar alert still drafts a message. It should instead return an
accept message to the calendar backend").

Fastmail puts an invitation on your calendar when the mail comes in, with you as an attendee who hasn't answered.
Accept or Decline finds that event over CalDAV (caldav.fastmail.com) and sets your own PARTSTAT on it; Fastmail then
sends the organizer the reply itself (CalDAV scheduling). Nothing else on the event changes, no mail is drafted.

The sign-in: a Fastmail app password, kept in the macOS Keychain (puffs_secrets, item
"fastmail-caldav"), put there once with  python3 tools/puffs_caldav.py setup  (asked for without echo). Never
in a file, a log, the chat or git. Standard library only.

The same password also sends pictures, and only those, to the people on the owner's list (27 Dec:
"Yes, use the one it has"): puffs_mail.smtp_picture. So it needs mail access too, not calendars alone.
"""
from __future__ import annotations

import base64
import json
import re
import time
import urllib.error
import urllib.parse
import urllib.request
import xml.etree.ElementTree as ET

BASE = "https://caldav.fastmail.com/"
START = "/dav/calendars"            # (where Fastmail's /.well-known/caldav points; "/" itself is a 404)
KEYCHAIN_ITEM = "fastmail-caldav"
NS = {"d": "DAV:", "c": "urn:ietf:params:xml:ns:caldav"}
LOOK_BACK_S = 2 * 86400            # events from two days ago...
LOOK_AHEAD_S = 400 * 86400         # ...to about a year ahead
TIMEOUT = 15


class CalDavError(Exception):
    pass


class NotThere(CalDavError):
    pass


# ------------------------------------------------------------------ iCalendar, by its lines (nothing else touched)
def unfold(ics: str) -> list[str]:
    out: list[str] = []
    for line in ics.replace("\r\n", "\n").split("\n"):
        if line[:1] in (" ", "\t") and out:
            out[-1] += line[1:]
        else:
            out.append(line)
    while out and out[-1] == "":
        out.pop()
    return out


def fold(lines: list[str]) -> str:
    out = []
    for line in lines:
        b = line.encode()
        if len(b) <= 75:
            out.append(line)
            continue
        part, cur = [], ""
        for ch in line:   # (by characters: never splits a UTF-8 sequence)
            if len((cur + ch).encode()) > (75 if not part else 74):
                part.append(cur)
                cur = ""
            cur += ch
        part.append(cur)
        out.append(part[0] + "".join("\r\n " + p for p in part[1:]))
    return "\r\n".join(out) + "\r\n"


def _prop(line: str) -> tuple[str, str, str]:
    """NAME, ;params (raw), value. Quoted params can hold ':' and ';'."""
    i, q = 0, False
    while i < len(line):
        c = line[i]
        if c == '"':
            q = not q
        elif c == ":" and not q:
            break
        i += 1
    head, value = line[:i], line[i + 1:]
    name, _, params = head.partition(";")
    return name.upper(), params, value


def _param(params: str, key: str) -> str:
    m = re.search(r'(?:^|;)' + key + r'=("([^"]*)"|[^;]*)', params, re.I)
    return (m.group(2) if m and m.group(2) is not None else m.group(1) if m else "") or ""


def _mail(value: str) -> str:
    v = value.strip()
    return v[7:].lower() if v.lower().startswith("mailto:") else v.lower()


def vevents(ics: str) -> list[dict]:
    """Each VEVENT's summary, organizer, attendees {mail: partstat}, sequence, recurrence-id."""
    evs, cur, depth = [], None, 0
    for line in unfold(ics):
        name, params, value = _prop(line)
        if name == "BEGIN" and value.upper() == "VEVENT":
            cur, depth = {"summary": "", "organizer": "", "attendees": {}, "recur": ""}, 0
        elif cur is not None and name == "BEGIN":
            depth += 1   # (a VALARM inside)
        elif cur is not None and name == "END" and value.upper() != "VEVENT":
            depth -= 1
        elif name == "END" and value.upper() == "VEVENT" and cur is not None:
            evs.append(cur)
            cur = None
        elif cur is not None and depth == 0:
            if name == "SUMMARY":
                cur["summary"] = value.replace("\\,", ",").replace("\\;", ";").replace("\\n", " ")
            elif name == "ORGANIZER":
                cur["organizer"] = _mail(value)
            elif name == "ATTENDEE":
                cur["attendees"][_mail(value)] = (_param(params, "PARTSTAT") or "NEEDS-ACTION").upper()
            elif name == "RECURRENCE-ID":
                cur["recur"] = value
    return evs


def set_partstat(ics: str, mine: set[str], partstat: str) -> tuple[str, int]:
    """Your ATTENDEE lines (any of your addresses) to partstat, RSVP dropped; every other line as it was.
    Returns the new text and how many lines changed."""
    lines, n, depth = unfold(ics), 0, 0
    for i, line in enumerate(lines):
        name, params, value = _prop(line)
        if name in ("BEGIN", "END"):
            depth += 1 if name == "BEGIN" else -1
            continue
        if name != "ATTENDEE" or _mail(value) not in mine:
            continue
        kept = [p for p in _split_params(params) if p and not re.match(r"(?i)(PARTSTAT|RSVP)=", p)]
        lines[i] = "ATTENDEE;" + ";".join(kept + ["PARTSTAT=" + partstat]) + ":" + value if kept else \
            "ATTENDEE;PARTSTAT=" + partstat + ":" + value
        n += 1
    return fold(lines), n


def _split_params(params: str) -> list[str]:
    out, cur, q = [], "", False
    for c in params:
        if c == '"':
            q = not q
        if c == ";" and not q:
            out.append(cur)
            cur = ""
        else:
            cur += c
    out.append(cur)
    return out


# ------------------------------------------------------------------ matching an alert to its event
def _words(s: str) -> set[str]:
    return {w for w in re.findall(r"[a-z0-9]+", (s or "").lower()) if len(w) > 2 and w not in ("invitation", "updated", "invite")}


def pick(candidates: list[dict], item: dict, mine: set[str]) -> dict | None:
    """The event the alert is about: you're on it, title words shared with the mail's subject, its organizer
    sent the mail, still unanswered. None when nothing fits or two fit equally well."""
    frm = (item.get("from_addr") or "").lower()
    want = _words(item.get("subject", "")) | _words(item.get("title", ""))
    best: dict[str, tuple[int, dict]] = {}
    for c in candidates:
        for ev in c["events"]:
            mine_here = [m for m in ev["attendees"] if m in mine]
            if not mine_here or ev["recur"]:
                continue
            shared = len(_words(ev["summary"]) & want)
            by_sender = bool(frm) and ev["organizer"] == frm
            if not shared and not by_sender:
                continue
            score = 2 * shared + (3 if by_sender else 0) + \
                (2 if any(ev["attendees"][m] == "NEEDS-ACTION" for m in mine_here) else 0)
            if score > best.get(c["href"], (-1, None))[0]:
                best[c["href"]] = (score, c)
    if not best:
        return None
    ranked = sorted(best.values(), key=lambda s: -s[0])
    if len(ranked) > 1 and ranked[0][0] == ranked[1][0]:
        return None
    return ranked[0][1]


# ------------------------------------------------------------------ the server
class Fastmail:
    def __init__(self, user: str, password: str, opener=None, base: str = BASE):
        self.base = base
        self.user = user
        self.auth = "Basic " + base64.b64encode(f"{user}:{password}".encode()).decode()
        self.open = opener or urllib.request.build_opener().open

    def _req(self, method: str, url: str, body: bytes | None = None, headers: dict | None = None):
        h = {"Authorization": self.auth, "User-Agent": "Puffs"}
        h.update(headers or {})
        req = urllib.request.Request(urllib.parse.urljoin(self.base, url), data=body, method=method, headers=h)
        try:
            with self.open(req, timeout=TIMEOUT) as r:
                return r.status, dict(r.headers), r.read()
        except urllib.error.HTTPError as e:
            return e.code, dict(e.headers or {}), e.read() or b""

    def _propfind(self, url: str, props: str, depth: str) -> ET.Element:
        body = f'<?xml version="1.0"?><d:propfind xmlns:d="DAV:" xmlns:c="urn:ietf:params:xml:ns:caldav"><d:prop>{props}</d:prop></d:propfind>'
        code, _, data = self._req("PROPFIND", url, body.encode(), {"Depth": depth, "Content-Type": "application/xml"})
        if code == 401:
            raise CalDavError("Fastmail didn't take the sign-in")
        if code == 404:
            raise NotThere("PROPFIND 404")
        if code != 207:
            raise CalDavError(f"PROPFIND {code}")
        return ET.fromstring(data)

    def principal(self) -> str:
        """Your own page on the server: Fastmail says which, else the one it documents for a login."""
        own = "/dav/principals/user/" + urllib.parse.quote(self.user, safe="@") + "/"
        try:
            x = self._propfind(START, "<d:current-user-principal/>", "0")
        except NotThere:
            return own
        p = x.find(".//d:current-user-principal/d:href", NS)
        return p.text if p is not None and p.text else own

    def me(self) -> tuple[str, set[str]]:
        """The calendar home, and your addresses as Fastmail knows them."""
        x = self._propfind(self.principal(), "<c:calendar-home-set/><c:calendar-user-address-set/>", "0")
        home = x.find(".//c:calendar-home-set/d:href", NS)
        mine = {_mail(h.text or "") for h in x.findall(".//c:calendar-user-address-set/d:href", NS)}
        if home is None or not mine:
            raise CalDavError("no calendar home")
        return home.text, {m for m in mine if "@" in m}

    def calendars(self, home: str) -> list[str]:
        x = self._propfind(home, "<d:resourcetype/>", "1")
        out = []
        for r in x.findall("d:response", NS):
            if r.find(".//d:resourcetype/c:calendar", NS) is not None:
                out.append(r.find("d:href", NS).text)
        return out

    def events(self, cal: str, now: float) -> list[dict]:
        t0 = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime(now - LOOK_BACK_S))
        t1 = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime(now + LOOK_AHEAD_S))
        body = ('<?xml version="1.0"?><c:calendar-query xmlns:d="DAV:" xmlns:c="urn:ietf:params:xml:ns:caldav">'
                '<d:prop><d:getetag/><c:calendar-data/></d:prop><c:filter><c:comp-filter name="VCALENDAR">'
                f'<c:comp-filter name="VEVENT"><c:time-range start="{t0}" end="{t1}"/></c:comp-filter>'
                '</c:comp-filter></c:filter></c:calendar-query>')
        code, _, data = self._req("REPORT", cal, body.encode(), {"Depth": "1", "Content-Type": "application/xml"})
        if code != 207:
            raise CalDavError(f"REPORT {code}")
        out = []
        for r in ET.fromstring(data).findall("d:response", NS):
            href, etag, ics = r.find("d:href", NS), r.find(".//d:getetag", NS), r.find(".//c:calendar-data", NS)
            if href is None or ics is None or not ics.text:
                continue
            out.append({"href": href.text, "etag": etag.text if etag is not None else "", "ics": ics.text,
                        "events": vevents(ics.text)})
        return out

    def put(self, href: str, ics: str, etag: str) -> int:
        h = {"Content-Type": "text/calendar; charset=utf-8"}
        if etag:
            h["If-Match"] = etag
        code, _, _ = self._req("PUT", href, ics.encode(), h)
        return code


def rsvp(item: dict, status: str, server: Fastmail, now: float | None = None, log=print) -> bool:
    """Accept ("accepted") or Decline ("declined") the invite the alert is about. True once Fastmail took it."""
    partstat = {"accepted": "ACCEPTED", "declined": "DECLINED"}[status]
    home, mine = server.me()
    cands = []
    for cal in server.calendars(home):
        cands += server.events(cal, now if now is not None else time.time())
    hit = pick(cands, item, mine)
    if not hit:
        log(f"rsvp: no single event on the calendar fits this invite ({len(cands)} looked at)")
        return False
    ics, n = set_partstat(hit["ics"], mine, partstat)
    if not n:
        return False
    code = server.put(hit["href"], ics, hit["etag"])
    log(f"rsvp: {partstat.lower()} on the calendar ({code})")
    return code in (200, 201, 204)


def sign_in(secrets) -> tuple[str, str] | None:
    """(login, app password) from the Keychain, or None when there isn't one."""
    try:
        text = secrets.get(KEYCHAIN_ITEM) if secrets.available() else None
        got = json.loads(text) if text else None
    except Exception:
        return None
    if not isinstance(got, dict) or not got.get("user") or not got.get("password"):
        return None
    return got["user"], got["password"]


def from_keychain(secrets) -> Fastmail | None:
    """The server with the stored sign-in, or None when there isn't one (Accept then says it can't yet)."""
    got = sign_in(secrets)
    return Fastmail(*got) if got else None
