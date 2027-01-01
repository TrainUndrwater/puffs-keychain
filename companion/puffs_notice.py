"""What's worth noticing in the calendar, worked out here and not by a model (31 Dec):
the last or first day of something, and two things at once. Said only when it is certain.

The days ahead come from the Mac's calendar reader (every account). It can't look back, so the 14 days before come from
Fastmail, read once a day in the background with the sign-in invites are answered with: what has been doesn't change.
A run is something on at least two weekdays in a row before (or after): a weekly class, or a one-off, is never "last".
No past, or no days ahead: nothing is said about first and last. Everything is compared on this Mac; only the short
facts about today and tomorrow go into the answer. Of a place only the town is kept, for puffs_ahead's search alone."""
from __future__ import annotations

import datetime as dt
import re
import threading
import time
import xml.etree.ElementTree as ET
from zoneinfo import ZoneInfo

DAYS = 14
RUN = 2                          # weekdays in a row, beside the day itself
HEAD = "\nWorth noticing (worked out from the calendar, certain; end your answer on it: with the place given below, by name, when there is one):"
_AREA = re.compile(r", [A-Z]{2} ([0-9]{5})(?![A-Za-z0-9])")


def key(title: str) -> str:
    return " ".join(str(title).split()).casefold()


def area_of(place: str) -> str:
    """'12 Elm Rd, Exampleton, XY 00000' -> '00000', else '' (home's town is asked for then): a town's name can't be told from a person's
    or a house's (31 Dec), so none is ever passed on. The same on the keychain: firmware notice_logic.c nt_area."""
    got = _AREA.findall(" ".join(re.sub(r"\\n|[\r\n]+", ", ", str(place)).replace("\\", "").split()))
    return got[-1] if got else ""


def _when(params: str, value: str) -> dt.date | None:
    try:
        if len(value) == 8:
            return dt.datetime.strptime(value, "%Y%m%d").date()
        t = dt.datetime.strptime(value.rstrip("Z"), "%Y%m%dT%H%M%S")
        zone = re.search(r"TZID=\"?([^;:\"]+)", params)
        if value.endswith("Z"):
            t = t.replace(tzinfo=dt.timezone.utc)
        elif zone:
            t = t.replace(tzinfo=ZoneInfo(zone[1]))
        return t.astimezone().date() if t.tzinfo else t.date()
    except (ValueError, KeyError, OSError):
        return None


def read_past(server, now: dt.datetime) -> dict:
    """{title key: {"days": set of dates, "area": ""}} from 14 days ago through tomorrow. Any calendar failing raises."""
    import puffs_caldav
    import puffs_fastmail_kit
    out: dict = {}
    midnight = now.replace(hour=0, minute=0, second=0, microsecond=0).astimezone()
    ask = puffs_fastmail_kit.ask(midnight - dt.timedelta(days=DAYS), midnight + dt.timedelta(days=2)).encode()
    home, _ = server.me()
    for cal in server.calendars(home):
        code, _, data = server._req("REPORT", cal, ask, {"Depth": "1", "Content-Type": "application/xml; charset=utf-8"})
        if code != 207:
            raise puffs_caldav.CalDavError(f"REPORT {code}")
        for x in ET.fromstring(data).iter("{urn:ietf:params:xml:ns:caldav}calendar-data"):
            ev: dict = {}
            for line in puffs_caldav.unfold(x.text or ""):
                name, _, value = line.partition(":")
                name, _, params = name.partition(";")
                if line == "BEGIN:VEVENT":
                    ev = {}
                elif line == "END:VEVENT":
                    if ev.get("day") and ev.get("title") and ev.get("status") != "CANCELLED":
                        one = out.setdefault(key(ev["title"]), {"days": set(), "area": ""})
                        one["days"].add(ev["day"])
                        one["area"] = ev.get("area") or one["area"]
                elif name == "DTSTART":
                    ev["day"] = _when(params, value)
                elif name == "SUMMARY":
                    ev["title"] = re.sub(r"\\(.)", r"\1", value)
                elif name == "LOCATION":
                    ev["area"] = area_of(value)
                elif name == "STATUS":
                    ev["status"] = value.strip().upper()
    return out


class Past:
    """The days before, kept for the day. get() never makes an answer wait more than `wait`."""

    def __init__(self, server=None, log=print, now=dt.datetime.now, ahead=None, then=None):
        self.server, self.log, self.now, self.ahead = server or self._fastmail, log, now, ahead
        self.then, self.counted = then or (lambda rows, past: None), ""      # then: puffs_ahead.Ready.consider
        self.lock, self.day, self.got, self.ready = threading.Lock(), None, None, threading.Event()

    @staticmethod
    def _fastmail():
        import puffs_caldav
        import puffs_secrets
        return puffs_caldav.from_keychain(puffs_secrets)

    def fetch(self) -> None:
        """At the bridge's start and each call's: a new day is read once; one that failed, again at the next call."""
        with self.lock:
            today = self.now().date()
            if self.day == today and (self.got is not None or not self.ready.is_set()):
                return
            self.day, self.got, self.ready = today, None, threading.Event()
            ready = self.ready
        threading.Thread(target=self._run, args=(today, ready), daemon=True, name="calendar-past").start()

    def _run(self, today, ready) -> None:
        got, t0 = None, time.monotonic()
        try:
            server = self.server()
            got = read_past(server, self.now()) if server else None
            self.log("calendar: no Fastmail sign-in, so the days before aren't known" if got is None else
                     f"calendar: the days before read, {DAYS} days, {(time.monotonic() - t0) * 1000:.0f} ms, "
                     f"{sum(len(v['days']) for v in got.values())} events")
        except Exception as e:               # noqa: BLE001 - nothing is noticed then
            self.log(f"calendar: the days before couldn't be read ({type(e).__name__})")
        with self.lock:
            if self.day == today:
                self.got = got
        ready.set()
        self._count(got)

    def again(self) -> None:
        """Every half hour: a new day is read, and an event that changed is seen."""
        self.fetch()
        with self.lock:
            got = self.got if self.ready.is_set() else None
        self._count(got)

    def _count(self, got) -> None:
        if got is not None and self.ahead:   # how many, never what
            try:
                rows = self.ahead()
                self.then(rows, got)
                n = facts(rows, got, self.now())
                said = ("calendar: the days ahead couldn't be read" if rows is None else
                        f"calendar: worth noticing today: {n.count(': today is ') + n.count(' overlap today.')}, "
                        f"a last day: {n.count(': today is the last')}")
                if said != self.counted:
                    self.counted = said
                    self.log(said)
            except Exception as e:           # noqa: BLE001 - only the log's line is lost
                self.log(f"calendar: nothing counted ({type(e).__name__})")

    def get(self, wait: float = 0.8) -> dict | None:
        self.ready.wait(wait)
        with self.lock:
            return self.got if self.day == self.now().date() else None


def week_before(past, words: list[str], today: dt.date) -> str:
    """The last 7 days' events with one of the words in them, from what was read at the start: nothing is waited for."""
    got = past.get(0) if past else None
    out = [(d, title) for title, v in (got or {}).items() if any(w in title.lower() for w in words)
           for d in v["days"] if 0 < (today - d).days <= 7]
    return "\n".join(f"{d:%a %Y-%m-%d} (past) {title}" for d, title in sorted(out)[:12])


def town(past: dict | None, lines: list[str], notes: list[str]) -> str:
    """The town of what's noticed today, else of what is left today, when it is one and the same; "" when unsure."""
    for some in (notes, lines):
        got = {v["area"] for k, v in (past or {}).items() if v["area"] and any(k in key(x) for x in some)}
        if got:
            return got.pop() if len(got) == 1 else ""
    return ""


def _rows(rows) -> list[tuple]:
    """The reader's lines as (start, end, all day, title), the same event in two calendars once."""
    out = {}
    for r in rows:
        p = (r.split("\t") + [""] * 5)[:5]
        try:
            a, b = (dt.datetime.fromisoformat(x).replace(tzinfo=None) for x in p[:2])
        except ValueError:
            continue
        if p[4].strip():
            out.setdefault((a, b, key(p[4])), (a, b, p[2] == "1", " ".join(p[4].split())))
    return sorted(out.values(), key=lambda e: e[0])


def _in_a_row(days: set, day: dt.date, step: int) -> list[dt.date]:
    """The weekdays right before (or after) that have it, none missing; a weekend day only if it has it too."""
    got, d = [], day
    for _ in range(DAYS):
        d += dt.timedelta(days=step)
        if d in days:
            got.append(d)
        elif d.weekday() < 5:
            break
    return got


def _names(days: list[dt.date]) -> str:
    n = [f"{d:%A}" for d in sorted(days)]
    return f"the {len(n)} days before" if len(n) > 5 else ", ".join(n[:-1]) + " and " + n[-1]


def facts(rows, past: dict | None, now: dt.datetime) -> str:
    """rows: the reader's lines from today through 15 days ahead, or None when they couldn't be read."""
    if rows is None:
        return ""
    events, today, out = _rows(rows), now.date(), []
    for day, word in ((today, "today"), (today + dt.timedelta(days=1), "tomorrow")):
        told, timed = set(), []
        for a, b, whole, title in events:
            last = (b - dt.timedelta(seconds=1)).date()
            if not a.date() <= day <= last or key(title) in told:
                continue
            told.add(key(title))
            mine = (past or {}).get(key(title))
            if last > a.date() and (whole or b - a >= dt.timedelta(days=1)):       # one entry over several days
                n = (last - a.date()).days + 1
                if day in (last, a.date()):
                    out.append(f'"{title}": {word} is the {"last" if day == last else "first"} of its {n} days.')
                continue
            if not whole:
                timed.append((a, b, title))
            if not mine or day not in mine["days"]:       # Fastmail doesn't have it: nothing is known about before
                continue
            later = {e[0].date() for e in events if key(e[3]) == key(title) and e[0].date() > day}
            before = {d for d in mine["days"] if d < day} | {e[0].date() for e in events if key(e[3]) == key(title) and e[0].date() < day}
            row = _in_a_row(before, day, -1)
            if len(row) >= RUN and not later:
                out.append(f'"{title}": {word} is the last one. It was also on {_names(row)}, and the calendar has none in the next {DAYS} days.')
            elif not before and len(_in_a_row(later, day, 1)) >= RUN:
                out.append(f'"{title}": {word} is the first one, with more on the days after.')
        for i, (a, b, title) in enumerate(timed):
            out += [f'"{title}" and "{t}" overlap {word}.' for c, d, t in timed[i + 1:] if c < b and a < d]
    return HEAD + "\n" + "\n".join(out[:6]) if out else ""
