"""Fastmail on Puffs itself, for calls while the Mac is off (29 Dec).

Two sign-ins made only for Puffs, so either can be ended at Fastmail without touching the Mac's own:
  a JMAP API token with "Email" and "Email submission": read mail, save drafts, send pictures
  an app password for calendars alone (Fastmail has no calendar over JMAP yet)
Never the Mac's "Puffs Calendar" app password, which can read and send mail.

They are typed into  python3 tools/puffs_fastmail.py setup, which checks them, finds the folders and calendars once, and
keeps it all in the macOS Keychain (item ITEM). Puffs takes it from GET /mail/kit, over the sealed link at home only, and
keeps it in its flash. No item: 410, and Puffs erases its copy. Who a picture may be sent to isn't kept here: it is read
from the settings file each time (puffs_picture), so the list has one home.

That nothing is deleted, and pictures go only to trusted contacts, is kept by Puffs' own code (firmware/main/
mailcal_logic.c). Fastmail has no sign-in that saves drafts but can't delete or send elsewhere: whoever copies these two
could do both, and the setup says so.
"""
from __future__ import annotations

import datetime as dt
import hashlib
import imaplib
import json
import subprocess
import urllib.error
import urllib.parse
import xml.etree.ElementTree as ET

import puffs_caldav
import puffs_mail
import puffs_picture
import puffs_secrets

ITEM = "fastmail-on-puffs"
MOST = 3600                     # mailcal_logic.h MC_KIT_MAX
CALS, PEOPLE, SAYS = 6, 8, 6    # MC_CALS, MC_PEOPLE, MC_SAYS
CORE, MAIL, SUBMIT = "urn:ietf:params:jmap:core", "urn:ietf:params:jmap:mail", "urn:ietf:params:jmap:submission"
SESSION = "https://api.fastmail.com/jmap/session"
API = "https://api.fastmail.com/jmap/api/"      # the two Puffs uses (MC_HOST_MAIL)


class KitError(Exception):
    """What is wrong, in plain words, never with a sign-in in it."""


# ---- what Puffs gets
def kept() -> dict | None:
    """What setup kept; None: nothing there (told apart from a Keychain that can't be read now, SecretError)."""
    r = puffs_secrets._run(["find-generic-password", "-s", puffs_secrets.SERVICE, "-a", ITEM])
    if r.returncode == 44:       # errSecItemNotFound
        return None
    if r.returncode:
        raise puffs_secrets.SecretError("the Keychain can't be read now")
    puffs_secrets._cache.pop(ITEM, None)     # setup is another process: never an old copy
    text = puffs_secrets.get(ITEM)
    if not text:
        raise puffs_secrets.SecretError("the Keychain can't be read now")
    return json.loads(text)


def whole(cfg: dict, d: dict) -> dict:
    """The kit as Puffs reads it (mc_kit_read)."""
    me = puffs_picture.owner(cfg)
    if not me or me.lower() != str(d["me"]).lower():
        raise KitError("your own address in the settings (mail_me) isn't the one this sign-in sends from")
    k = {f: d[f] for f in ("user", "pass", "token", "acct", "ident", "me", "name", "inbox", "drafts", "sent", "skip", "cals")}
    who = puffs_picture.people(cfg)
    if len(who) > PEOPLE:
        raise KitError(f"Puffs has room for {PEOPLE} people on the list")
    k["people"] = [{"name": p["name"], "address": p["address"], "says": sorted(p["says"])[:SAYS]} for p in who]
    k["v"] = hashlib.sha256(json.dumps(k, sort_keys=True).encode()).hexdigest()[:16]
    if len(dump(k)) > MOST:
        raise KitError("it is too long for Puffs' settings memory")
    return k


def dump(k: dict) -> bytes:
    return json.dumps(k, separators=(",", ":"), ensure_ascii=False).encode()


def kit(cfg: dict, have: str = "") -> tuple[int, bytes]:
    """For GET /mail/kit?have=<the v Puffs has>. No network."""
    try:
        d = kept()
        if d is None:
            return 410, b"{}"
        k = whole(cfg, d)
    except (KitError, puffs_secrets.SecretError, OSError, subprocess.SubprocessError, ValueError, KeyError, TypeError):
        return 503, b"{}"        # Puffs keeps what it has and asks again
    return (204, b"") if have == k["v"] else (200, dump(k))


# ---- setup: what the sign-ins can do, and where things are
def look_mail(token: str, me: str, http=puffs_mail._http) -> dict:
    auth = {"Authorization": f"Bearer {token}"}
    try:
        s = http(SESSION, None, auth)
        acct = s["primaryAccounts"][MAIL]
        if SUBMIT not in s.get("capabilities", {}) or s["accounts"][acct].get("isReadOnly"):
            raise KitError("that token can't save drafts and send: it needs both \"Email\" and \"Email submission\"")
        r = http(API, {"using": [CORE, MAIL, SUBMIT], "methodCalls": [
            ["Mailbox/get", {"accountId": acct, "ids": None, "properties": ["id", "role"]}, "m"],
            ["Identity/get", {"accountId": acct}, "i"]]}, auth)
    except urllib.error.HTTPError as e:
        raise KitError("Fastmail didn't take that token" if e.code in (401, 403) else f"Fastmail answered {e.code}") from None
    except OSError as e:
        raise KitError(f"Fastmail couldn't be reached ({type(e).__name__})") from None
    except (KeyError, TypeError):
        raise KitError("that token has no mail in it") from None
    got = {tag: a for name, a, tag in r["methodResponses"] if name != "error"}
    if "m" not in got or "i" not in got:
        raise KitError("Fastmail didn't list the folders and sending addresses for that token")
    box = {b.get("role"): b["id"] for b in got["m"]["list"] if b.get("role")}
    ident = next((i for i in got["i"]["list"] if str(i.get("email", "")).lower() == me.lower()), None)
    if ident is None:
        raise KitError("that account doesn't send from your own address in the settings (mail_me)")
    missing = [r for r in ("inbox", "drafts", "sent") if r not in box]
    if missing:
        raise KitError("Fastmail lists no " + ", ".join(missing) + " folder")
    return {"acct": acct, "ident": ident["id"], "me": ident["email"], "name": ident.get("name") or "",
            "inbox": box["inbox"], "drafts": box["drafts"], "sent": box["sent"],
            "skip": [box[r] for r in ("trash", "junk") if r in box]}


def opens_mail(user: str, password: str, imap=imaplib.IMAP4_SSL) -> bool:
    """Whether that app password also opens mail, which it shouldn't. Nothing is read."""
    try:
        c = imap("imap.fastmail.com", 993, timeout=15)
    except OSError as e:
        raise KitError(f"Fastmail's mail server couldn't be reached to check that password ({type(e).__name__})") from None
    try:
        c.login(user, password)
        return True
    except imaplib.IMAP4.abort:
        raise KitError("the line dropped while checking that password: run it again") from None
    except imaplib.IMAP4.error:
        return False
    finally:
        try:
            c.logout()
        except (OSError, imaplib.IMAP4.error):
            pass


def ask(t0: dt.datetime, t1: dt.datetime) -> str:
    """The same question Puffs asks a calendar (mc_cal_ask; tests/host/test_mailcal.py holds the two together)."""
    a, b = (t.astimezone(dt.timezone.utc).strftime("%Y%m%dT%H%M%SZ") for t in (t0, t1))
    props = "".join(f'<c:prop name="{p}"/>' for p in
                    ("SUMMARY", "DTSTART", "DTEND", "DURATION", "LOCATION", "STATUS", "RRULE", "RECURRENCE-ID"))
    return ('<?xml version="1.0" encoding="utf-8"?><c:calendar-query xmlns:d="DAV:" xmlns:c="urn:ietf:params:xml:ns:caldav"><d:prop>'
            f'<c:calendar-data><c:comp name="VCALENDAR"><c:comp name="VEVENT">{props}</c:comp></c:comp>'
            f'<c:expand start="{a}" end="{b}"/></c:calendar-data></d:prop><c:filter><c:comp-filter name="VCALENDAR">'
            f'<c:comp-filter name="VEVENT"><c:time-range start="{a}" end="{b}"/></c:comp-filter></c:comp-filter></c:filter>'
            '</c:calendar-query>')


def look_calendars(server, now: dt.datetime | None = None) -> tuple[list[str], int, int, int, int]:
    """The calendars' paths; how many there were; the next month's events; how many of
    those repeat but came back unwritten; how many still name a time zone (Puffs reads UTC, or its own zone)."""
    try:
        home, _ = server.me()
        found = [urllib.parse.urlparse(c).path for c in server.calendars(home)]
        found = [c for c in found if c.startswith("/dav/calendars/") and ".." not in c]
        if not found:
            raise KitError("that password opens no calendars")
        t0 = now or dt.datetime.now(dt.timezone.utc)
        events = unwritten = zoned = 0
        for c in found[:CALS]:
            code, _, data = server._req("REPORT", c, ask(t0, t0 + dt.timedelta(days=31)).encode(),
                                        {"Depth": "1", "Content-Type": "application/xml; charset=utf-8"})
            if code != 207:
                raise KitError(f"a calendar answered {code}")
            for x in ET.fromstring(data).iter("{urn:ietf:params:xml:ns:caldav}calendar-data"):
                lines = puffs_caldav.unfold(x.text or "")
                events += lines.count("BEGIN:VEVENT")
                unwritten += sum(line.startswith("RRULE") for line in lines)
                zoned += sum(line.startswith("DTSTART;TZID=") for line in lines)
    except puffs_caldav.CalDavError as e:
        raise KitError(f"the calendar password didn't work: {e}") from None
    except (OSError, ET.ParseError) as e:
        raise KitError(f"the calendars couldn't be read ({type(e).__name__})") from None
    return found[:CALS], len(found), events, unwritten, zoned


def forget() -> bool:
    r = puffs_secrets._run(["delete-generic-password", "-s", puffs_secrets.SERVICE, "-a", ITEM])
    puffs_secrets._cache.pop(ITEM, None)
    if r.returncode not in (0, 44):
        raise puffs_secrets.SecretError("the Keychain didn't delete it")
    return r.returncode == 0
