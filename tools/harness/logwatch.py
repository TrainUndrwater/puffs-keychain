"""Reads Puffs' own log (battery.log) and says what went wrong in real use. Read only.

Every check returns how many times the thing was SEEN happening (evidence) and how many times it went wrong (hits).
No evidence is "not tested", never "fine": on 25 Dec a Gallery test looked fine and had opened nothing.
"""
import datetime as dt
import re
import statistics

LINE = re.compile(r"^(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d|-) \+(\d+)s (.*)$")      # "-": the clock was lost with the power
BOOT = re.compile(r"^boot \(wake reason -?\d+\)(?: build ([0-9a-f]{7,}))?")
TICK = re.compile(r"^tick (\d+)% (\d+)mV usb (\d) chg (\d) stage (\w+) wifi (\d) rssi (-?\d+) .*?iram (\d+) low (\d+)"
                  r"(?: blk (\d+))?.*? psram (\d+) pblk (\d+)")
FULL_PICTURE_KB = 421    # what one full-size picture needs in one piece (Gallery, clips)


class Ev:
    __slots__ = ("at", "up", "text", "build", "boot", "tick")

    def __init__(self, at, up, text, build, boot):
        self.at, self.up, self.text, self.build, self.boot, self.tick = at, up, text, build, boot, None


def utc(ahead):
    """Is this how far UTC runs ahead of the clock here (7 h in summer, 8 in winter)?"""
    return any(abs(ahead.total_seconds() - h * 3600) < 300 for h in (7, 8))


def parse(lines):
    """-> (events, lines whose clock was wrong). A boot's first lines carry UTC until the clock is set, 7-8 h ahead;
    their real time is worked out from the uptime."""
    boots, cur, build, wrong = [], [], "unknown", 0
    for ln in lines:
        m = LINE.match(ln.rstrip("\n"))
        if not m:
            continue
        text = m.group(3)
        b = BOOT.match(text)
        if b:
            build = (b.group(1) or build)[:7]
            boots.append(cur)
            cur = []
        cur.append(Ev(None if m.group(1) == "-" else dt.datetime.strptime(m.group(1), "%Y-%m-%d %H:%M:%S"), int(m.group(2)), text, build, len(boots)))
    boots.append(cur)
    before = None
    for evs in boots:                    # lines with no time get theirs from the first timed line of the same start
        first = next((e for e in evs if e.at), None)
        for e in evs:
            if not e.at:
                e.at = first.at - dt.timedelta(seconds=first.up - e.up) if first else before and before + dt.timedelta(seconds=1 + e.up)
        evs[:] = [e for e in evs if e.at]
        before = evs[-1].at if evs else before
    said = [[(e.at, e.up, e.text) for e in evs] for evs in boots]      # one start copied again and again is one start (26 Dec: 5 copies)
    boots = [evs for i, evs in enumerate(boots) if i + 1 == len(boots) or not evs or said[i] != said[i + 1][:len(evs)]]
    out, after = [], None
    for evs in reversed(boots):          # newest first, so a boot too short to set its clock is placed before the next one
        if not evs:
            continue
        starts = [e.at - dt.timedelta(seconds=e.up) for e in evs]
        base = statistics.median_low(starts)                       # most lines agree; one from an older start, copied late, doesn't count
        local = [s for s in starts if utc(base - s)]
        base = first = statistics.median_low(local) if local else base
        if after and base > after + dt.timedelta(minutes=30):
            h = round((base - after).total_seconds() / 3600 + 0.49)
            base -= dt.timedelta(hours=max(1, h))
        for e in evs:
            real = base + dt.timedelta(seconds=e.up)
            if utc(e.at - real) or (base != first and abs((e.at - real).total_seconds()) > 1800):
                e.at, wrong = real, wrong + 1
        after = evs[0].at
        out[:0] = evs
    for e in out:
        t = TICK.match(e.text)
        if t:
            g = t.groups()
            e.tick = dict(pct=int(g[0]), mv=int(g[1]), usb=int(g[2]), chg=int(g[3]), stage=g[4], wifi=int(g[5]), rssi=int(g[6]),
                          iram=int(g[7]), low=int(g[8]), blk=int(g[9] or 0), psram=int(g[10]), pblk=int(g[11]))
    return out, wrong


class Result:
    def __init__(self):
        self.seen = {}       # build -> times it happened at all
        self.hits = []       # (at, build, what)
        self.numbers = {}    # build -> a short measured line
        self.marks = set()   # what tells two hits with the same words apart (a crash: where in the program); never on the page

    def saw(self, e, n=1):
        self.seen[e.build] = self.seen.get(e.build, 0) + n

    def hit(self, e, what):
        self.hits.append((e.at.strftime("%Y-%m-%d %H:%M"), e.build, what))


CHECKS = {}


def check(name):
    def deco(f):
        CHECKS[name] = f
        return f
    return deco


def _boots(evs):
    by = {}
    for e in evs:
        by.setdefault(e.boot, []).append(e)
    return list(by.values())


def _each(evs, r, seen, bad=None, what=None):
    """seen / bad: patterns. A line matching bad is a hit; one matching seen is evidence."""
    s, b = re.compile(seen), re.compile(bad) if bad else None
    for e in evs:
        if s.search(e.text):
            r.saw(e)
        m = b.search(e.text) if b else None
        if m:
            r.hit(e, what(m) if callable(what) else what)
    return r


@check("freeze")
def freeze(evs, r):
    return _each(evs, r, r"^boot \(|^tick ", r"restarted after a freeze, (\d+) ms in '([^']*)'",
                 lambda m: f"Stuck for {int(m[1]) // 1000} s, then restarted itself (busy with: {m[2]})")


@check("crash")
def crash(evs, r):
    """A stored crash is told once: 'crash above: an old one' on the next boot isn't a new one. Where in the program it
    stopped is its mark, so another crash that reads the same isn't taken for one already told."""
    for e, after in zip(evs, [*evs[1:], None]):
        if e.text.startswith(("boot (", "tick ")):
            r.saw(e)
        m = re.match(r"reset reason (panic|int wdt|task wdt|other wdt|brownout)[^;]*(?:; last crash in task (\S+))?", e.text)
        if m:
            what = f"Crashed and restarted ({m[1]}{', in ' + m[2] if m[2] else ''})"
            r.hit(e, what)
            pc = re.search(r" at 0x([0-9a-f]+)", e.text)
            bt = re.match(r"crash detail: .*? bt ([0-9a-f ]+)", after.text) if after else None
            if pc:                                    # an abort always stops at the same address: its callers tell which one
                r.marks.add(" ".join([m[2] or "", pc[1], *(bt[1].split()[:4] if bt else [])]))
    return r


@check("restart_loop")
def restart_loop(evs, r):
    """Restarts nothing explains (no update, crash or freeze line), and 3 or more boots within 10 minutes."""
    prev, starts = [], []
    for boot in _boots(evs):
        first = boot[0]
        if first.text.startswith("boot ("):
            r.saw(first)
            head = " | ".join(e.text for e in boot[:12])
            planned = any("restart: new build" in e.text for e in prev[-15:]) or \
                (prev and prev[-1].build != first.build)
            planned = planned and "reset reason power" not in head       # an install never cuts the power
            told = re.search(r"reset reason (?!sw|power|usb|ext|unknown)|after a freeze", head)
            chip = re.search(r"power chip: on by .*?, off by (.*?), battery", head)      # from 29 Dec on; only true for a real power-on
            chip = chip[1] if chip and "reset reason power" in head else ""
            if not planned and not told and prev and chip != "button held":              # someone turned it off
                r.hit(first, f"Lost power and restarted (power chip: {'its battery connection went' if chip == '0x00' else chip})" if chip
                      else "Restarted with no reason in the log")
            if not planned:
                starts = [s for s in starts if (first.at - s).total_seconds() < 600] + [first.at]
                if len(starts) == 3:
                    r.hit(first, "3 restarts within 10 minutes")
        prev = boot
    return r


@check("memory_pieces")
def memory_pieces(evs, r):
    per, bad = {}, None
    for e in evs:
        if not e.tick:
            continue
        r.saw(e)
        per.setdefault(e.build, []).append(e.tick["pblk"])
        low = e.tick["pblk"] < FULL_PICTURE_KB
        if low and bad is None:
            bad = [e, e.tick["pblk"], e.at]
        elif low:
            bad[1], bad[2] = min(bad[1], e.tick["pblk"]), e.at
        if bad and (not low or e.boot != bad[0].boot):
            _pieces(r, bad)
            bad = None
    if bad:
        _pieces(r, bad)
    for b, v in per.items():
        n = sum(x < FULL_PICTURE_KB for x in v)
        r.numbers[b] = f"no room for a full-size picture {100 * n // len(v)}% of the time, largest piece down to {min(v)} KB"
    return r


def _pieces(r, bad):
    mins = (bad[2] - bad[0].at).total_seconds() / 60
    if mins >= 5:      # a picture on screen takes the room for a moment; that's its job
        r.hit(bad[0], f"No room for a full-size picture for {mins:.0f} min (largest free piece {bad[1]} KB, needs {FULL_PICTURE_KB})")


@check("memory_low")
def memory_low(evs, r, floor=10):
    worst, last = {}, {}
    for e in evs:
        if e.tick:
            r.saw(e)
            worst[e.build] = min(worst.get(e.build, 999), e.tick["low"])
            if e.tick["low"] < floor and last.get(e.boot, floor) > e.tick["low"]:
                last[e.boot] = e.tick["low"]
                r.hit(e, f"Working memory down to {e.tick['low']} KB")
        m = re.match(r"settings memory: (\d+) of (\d+) entries free", e.text)
        if m and int(m[1]) * 10 < int(m[2]):
            r.hit(e, f"Settings memory almost full: {m[1]} of {m[2]} entries free")
    for b, v in worst.items():
        r.numbers[b] = f"lowest {v} KB (below {floor} is a problem)"
    return r


@check("memory_leak")
def memory_leak(evs, r, kb_per_hour=3.0):
    """Free working memory while resting should stay flat (20 Dec: 13 KB an hour was leaking)."""
    for boot in _boots(evs):
        pts = [e for e in boot if e.tick and e.tick["stage"] in ("zzz", "dot") and e.up > 900]
        if len(pts) < 40 or pts[-1].up - pts[0].up < 7200:
            continue
        k = max(5, len(pts) // 5)
        a, b = statistics.median(p.tick["iram"] for p in pts[:k]), statistics.median(p.tick["iram"] for p in pts[-k:])
        hours = (pts[-1].up - pts[0].up) / 3600
        slope = (a - b) / hours
        r.saw(pts[-1])
        r.numbers[pts[-1].build] = f"{max(0, slope):.1f} KB an hour lost over {hours:.1f} h of rest"
        if slope > kb_per_hour and a - b >= 8:
            r.hit(pts[-1], f"Losing {slope:.1f} KB of working memory an hour while resting")
    return r


@check("stacks")
def stacks(evs, r, floor=700):
    """Room left in each task's stack. Running out is a crash (17, 21 and 22 Dec)."""
    worst = {}
    for e in evs:
        if "stacks left internal" not in e.text and "iram low stacks" not in e.text:
            continue
        r.saw(e)
        for name, left in re.findall(r"([A-Za-z_][\w ]*?):(\d+)", e.text.split(": ", 1)[1] if ": " in e.text else ""):
            if re.match(r"IDLE|ipc", name.strip()):       # small on purpose
                continue
            k = (e.build, name.strip())
            if int(left) < worst.get(k, 99999):
                worst[k] = int(left)
                if int(left) < floor:
                    r.hit(e, f"'{name.strip()}' has only {left} bytes of stack left")
    for (b, name), v in sorted(worst.items(), key=lambda kv: -kv[1]):
        r.numbers[b] = f"tightest: {name}, {v} bytes left"
    return r


@check("face_missing")
def face_missing(evs, r, away_s=5):
    last, held, seen = None, False, None
    for i, e in enumerate(evs):
        if e.text.startswith("pal: coming back"):
            held, seen = False, None
        elif e.text.startswith("pal: return held"):             # Messages is over home: nobody misses the face yet (29 Dec)
            held = True
        elif e.text.startswith("pal: return goes on"):
            seen = e.at
        m = re.match(r"pal: back \(camera player closed (\d+) ms ago\)", e.text)
        if m:
            away = (e.at - seen).total_seconds() if held and seen else int(m[1]) / 1000
            if away > away_s:
                r.hit(e, f"Home had no face for {int(away)} s after a camera video")
            held, seen = False, None
        if re.search(r"first frame shown|^pal: back|^card: face", e.text):
            r.saw(e)
        if re.match(r"pal: \S+ won't open", e.text):             # it may have another size and open a second later (29 Dec): only a face that stays away counts
            after = [x for x in evs[i + 1:i + 2000] if x.boot == e.boot]
            end = next((x for x in after if re.match(r"pal: (?:\S+ first frame shown|back|freed)", x.text)), None)
            away = ((end or (after or [e])[-1]).at - e.at).total_seconds()
            if away > away_s:
                r.hit(e, f"Home had no face for {int(away)} s: its file wouldn't open")
            continue
        m = re.search(r"pal: ([\w-]+) not shown (\d+) s after|pal: \w+ (no room for its .* STILL no room)|"
                      r"pal: (no room to come back yet)|pal: ([\w-]+) (?:frame \d+ of \d+ didn't read)|card: face (tansy) 0px", e.text)
        if not m:
            continue
        if last and (e.at - last).total_seconds() < 60:
            last = e.at                                  # the same moment, told again
            continue
        last = e.at
        r.hit(e, f"Face not on screen {m[2]} s after it was picked" if m[2] else
              "Face couldn't come back at once: no memory in one piece" if m[3] or m[4] else
              "Fell back to the built-in face, which isn't on the card" if m[6] else "A frame of the face couldn't be read from the card")
    return r


@check("card")
def card(evs, r, slow_ms=1000, pile=50):
    worst = {}
    for e in evs:
        m = re.match(r"card: face .*slowest (\d+) ms; inbox (\d+)", e.text)
        if not m:
            continue
        r.saw(e)
        worst[e.build] = max(worst.get(e.build, 0), int(m[1]))
        if int(m[1]) >= slow_ms:
            r.hit(e, f"One read from the memory card took {int(m[1]) / 1000:.1f} s")
        if int(m[2]) >= pile:
            r.hit(e, f"{m[2]} recordings piled up on the card")
    for b, v in worst.items():
        r.numbers[b] = f"slowest read {v} ms"
    return r


@check("gallery_size")
def gallery_size(evs, r):
    return _each(evs, r, r"^gallery: full screen in", r"^gallery: full screen in .*?(?<!\d)352 px", "A picture opened at the small size (352, not 464)")


def clips(evs):
    """-> (is it a Gallery drawing, frames shown, fps, event) for every video or animated drawing that ended. Both use the
    same player and the same log line; "plays its frames" ("player started" from 27 Dec on) only says a drawing was started (26 Dec: 0 frames came)."""
    drawing = False
    for e in evs:
        if re.match(r"gallery: drawing \d+ (?:plays its frames|player started)", e.text):
            drawing = True
        elif re.match(r"camera player open|boot \(", e.text):
            drawing = False
        m = re.match(r"camera clip: (\d+) frames shown, ([\d.]+) fps", e.text)
        if m:
            yield drawing, int(m[1]), float(m[2]), e
            drawing = False


def first_play(evs, e, frames):
    """Was this the first time a camera video played? It then shows its pictures as they arrive (chosen 20 Dec: slow first,
    then again at full speed), so its fps is loading time. Only a video that was all there from the start is counted."""
    i = next(i for i, x in enumerate(evs) if x is e)
    for x in reversed(evs[:i]):
        if re.match(r"camera player open|boot \(", x.text):
            break
        if x.text.startswith("camera clip saved:"):
            return True                               # it finished loading while it played
    for x in evs[i + 1:]:
        if re.match(r"camera player open|boot \(", x.text) or (x.at - e.at).total_seconds() > 60:
            break
        m = re.match(r"camera clip saved: \d+ frames .* (\d+) there already", x.text)
        if m and int(m[1]):
            return True                               # closed before it had finished loading
    return frames > 25                                # once slowly, then the replay: one number for both


def _closed_at_once(evs, e):
    """Closed within 1.5 s of being opened, so its first picture had no time to come."""
    i = next(i for i, x in enumerate(evs) if x is e)
    for x in evs[i:i + 12]:
        m = re.match(r"arena: back after (\d+) ms \(Gallery picture", x.text)
        if m:
            return int(m[1]) < 1500
    return False


@check("gallery_still")
def gallery_still(evs, r):
    for e in evs:
        if re.match(r"gallery: drawing \d+ stays still", e.text):
            r.saw(e)
            r.hit(e, "An animated drawing opened as a still")
    for drawing, frames, _, e in clips(evs):
        if drawing:
            r.saw(e)
            if not frames and not _closed_at_once(evs, e):
                r.hit(e, "An animated drawing was started but never moved")
    return r


@check("camera_clip")
def camera_clip(evs, r, fps=3.0):
    stuck = None
    for drawing, frames, got, e in clips(evs):
        if not drawing:
            r.saw(e)
            if first_play(evs, e, frames):
                continue
            r.numbers.setdefault(e.build, []).append(got)
            if got < fps:
                r.hit(e, f"A camera video that was already loaded ran at {got} frames a second")
    camera = False                                    # who has the player: Gallery drawings use the same one, and gallery_still counts those
    for e in evs:
        if re.match(r"camera (?:alert|player open)\b", e.text):
            camera = True
        elif re.match(r"gallery: (?:.*opens drawing|drawing \d+ )|arena: lent to Gallery picture|boot \(", e.text):
            camera = False
        if camera and re.match(r"camera clip: (?:no room|gave up after \d+ tries), the still stays", e.text):
            r.saw(e)
            stuck = e
        elif stuck and re.match(r"camera clip: (playing|\d+ frames shown)|perf .*camclip", e.text):
            stuck = None                              # it got its room a moment later and played (25 Dec)
        elif stuck and re.match(r"camera player close|pal: coming back \(camera player closed\)|boot ", e.text):
            r.hit(stuck, "A camera video never started: only its still showed")
            stuck = None
    r.numbers = {b: f"typical {statistics.median(v):.1f} fps over {len(v)} plays" for b, v in r.numbers.items()}
    return r


@check("camera_cut")
def camera_cut(evs, r):
    """The player closed while the video was still coming in: the save then finds just the shown frames there already."""
    shown = 0
    for e in evs:
        m = re.match(r"camera clip: (\d+) frames shown", e.text)
        if m:
            r.saw(e)
            shown = int(m[1])
        m = re.match(r"camera clip saved: (\d+) frames .* (\d+) there already", e.text)
        if m and 0 < int(m[2]) == shown < int(m[1]):
            r.hit(e, f"A camera video closed after {shown} of its {m[1]} pictures")
            shown = 0
    return r


@check("camera_picture")
def camera_picture(evs, r):
    return _each(evs, r, r"^camera alert \w+: (waking the screen|card only)", r"^camera alert \w+: card only \(no picture in (\d+) s\)",
                 lambda m: f"An alert came with no picture (waited {m[1]} s)")


@check("alerts_clear")
def alerts_clear(evs, r, wait=60):
    """Clear all: what was cleared has to reach the Mac, or the alerts come back. A Mac that's off is asked again later: fine."""
    for i, e in enumerate(evs):
        if re.match(r"alerts clear: \d+ of them", e.text):
            r.saw(e)
        if e.text.startswith("alerts clear: no room for its undo"):
            r.saw(e)
            r.hit(e, "Clear all did nothing: no memory for its Undo")
        if e.text.startswith("alerts clear: the Mac refused it"):
            r.hit(e, "The Mac refused to clear the alerts, so they can come back")
        if re.match(r"alerts clear: .*, to the Mac(?: #t)?$", e.text):
            later = [x for x in evs[i + 1:] if x.boot == e.boot]
            heard = any(x.text.startswith("alerts clear: the Mac ") and (x.at - e.at).total_seconds() <= wait for x in later)
            if not heard and later and (later[-1].at - e.at).total_seconds() > wait:
                r.hit(e, "Cleared alerts were never sent to the Mac")
    return r


@check("drawing_fail")
def drawing_fail(evs, r):
    return _each(evs, r, r'^drawing (\(animated\) )?".*?": (drawn|failed)', r'^drawing (?:\(animated\) )?".*": failed, (\d+) in (\d+) ms',
                 lambda m: f"A drawing failed after {int(m[2]) / 1000:.0f} s")


@check("drawing_twice")
def drawing_twice(evs, r, within=180):
    last = None
    for e in evs:
        m = re.match(r'^drawing (?:\(animated\) )?"(.*?)": drawn', e.text)
        if m and not e.text.endswith(", 0 KB"):           # a sample of ours, from the Mac: nothing was downloaded or paid for
            r.saw(e)
            if last and last[0] == m[1] and (e.at - last[1]).total_seconds() < within:
                r.hit(e, "The same picture was drawn (and paid for) twice")
            last = (m[1], e.at)
    return r


@check("drawing_lands")
def drawing_lands(evs, r):
    """One full-screen opening per drawing, and room to show it."""
    opened = {}
    for e in evs:
        m = re.match(r"drawing (\d+): (revealed|big reveal|still no room)", e.text)
        if not m:
            continue
        r.saw(e)
        if m[2] == "still no room":
            r.hit(e, 'A finished drawing had no room to show ("Tap to show the drawing")')
        else:
            k = (e.boot, m[1])
            opened[k] = opened.get(k, 0) + 1
            if opened[k] == 2:
                r.hit(e, "A drawing opened full screen by itself a second time")
    return r


@check("call_connect")
def call_connect(evs, r, slow=3500):
    for e in evs:
        m = re.match(r"live call: from \w+, offer (\d+) mac (-?\d+) answer (-?\d+) up (-?\d+) sound (-?\d+) ms, lasted (\d+) s", e.text)
        if m:
            r.saw(e)
            up = int(m[4])
            if up <= 0:
                r.hit(e, "A call never connected")
            else:
                r.numbers.setdefault(e.build, []).append(up)
                if up > slow:
                    r.hit(e, f"A call took {up / 1000:.1f} s to connect")
        elif re.match(r"live call: the Mac didn't take it", e.text):
            r.saw(e)
            r.hit(e, "A call couldn't reach the Mac")
    r.numbers = {b: f"typically {statistics.median(v) / 1000:.1f} s to connect ({len(v)} calls)" for b, v in r.numbers.items()}
    return r


@check("call_sound")
def call_sound(evs, r):
    for e in evs:
        m = re.match(r"live end: gaps (\d+), lost (\d+) ms", e.text) or re.match(r"live early: \d+ ms said while connecting, ()(\d+) ms lost", e.text)
        if m:
            r.saw(e)
            if int(m[2]):
                r.hit(e, f"{int(m[2])} ms of a call's sound was lost")
            if m[1] and int(m[1]) >= 5:
                r.hit(e, f"{m[1]} gaps in Puffs' voice during a call")
    return r


@check("words_shown")
def words_shown(evs, r):
    """Your turns heard against your turns shown as text, counted on Puffs (firmware 1eb807c6 on)."""
    for e in evs:
        m = re.search(r"live words: your turns heard (\d+), shown (\d+)(?: \((\d+) late words joined)?", e.text)
        if m:
            r.saw(e, int(m[1]))
            lost = int(m[1]) - int(m[2]) - int(m[3] or 0)      # late words join the bubble before: they are on the screen
            if lost > 0:
                r.hit(e, f"{lost} of {m[1]} things you said never showed as text")
        m = re.search(r"live words: .*bubbles left empty (\d+), words in an earlier turn's bubble (\d+)", e.text)      # f411290b on
        if m and int(m[1]):
            r.hit(e, f"{m[1]} of your bubbles stayed empty in a call")
        if m and int(m[2]):
            r.hit(e, f"Your words went into an older bubble {m[2]} times in a call")
    return r


FAULTS = [(r"vchat: fault: ", "Messages had no talking bar and no microphone"),
          (r"notes: fault: ", "The copy of your notes on Puffs gave up partway"),
          (r"music: saved groups: not copied \((?!no answer)", "Your saved speaker groups couldn't be kept on Puffs"),
          (r"\w[\w ]*: fault: ", "Puffs reported a fault of its own")]        # one the list doesn't know yet: its words stay off the page


# what an outside service was asked for, and whether that arrived. (the ask went well, it didn't, what happened)
SERVICES = (
    (r"sonos find: (?:only|second) try: (?:it plays|left)", r"sonos find: (?:only|second) try: (?:it didn't start|the leader never answered)", "Music was asked for and Sonos never started it"),
    (r"sonos find: after the call, playing", r"sonos find: after the call, not playing", "Music was asked for and Sonos never started it"),
    (r"mail: (?:search|read|draft) 2\d\d", r"mail: (?:search|read|draft) (?!2\d\d)-?\d+", "Mail didn't answer a request"),
    (r"mail: calendar, (\d+) of \1 answered", r"mail: calendar, \d+ of \d+ answered", "A calendar didn't answer"),
    (r"mail: picture \d+, (?:sent|in the inbox|a draft)", r"mail: picture(?:,| \d+, not)", "A picture couldn't be mailed"),
    (r"camera notes: asked after the call, 2\d\d", r"camera notes: asked after the call, ", "A camera note got no answer from OpenAI"),
)


@check("services")
def services(evs, r):
    """Real requests to outside services: did what was asked for arrive? "Sonos said it started" isn't proof, so that line isn't read."""
    tries = [e.at for e in evs if re.match(r"sonos find: (?:only|second) try: ", e.text)]
    again = {}
    for e in evs:
        if e.text.startswith("sonos find: after the call") and any(abs((e.at - t).total_seconds()) < 120 for t in tries):
            continue                                      # the same order, told in the older way too
        if e.text.startswith("sonos find: second try: it plays"):
            again[e.build] = again.get(e.build, 0) + 1
        for good, bad, what in SERVICES:
            fine = re.match(good, e.text)
            if fine or re.match(bad, e.text):
                r.saw(e)
                if not fine:
                    r.hit(e, what)
                break
    r.numbers = {b: f"{n} music requests only started on the second try" for b, n in again.items()}
    return r


@check("own_faults")
def own_faults(evs, r):
    """What Puffs itself noticed and wrote down as a fault (29 Dec), with the lines that say the same thing went well."""
    groups = [e.at for e in evs if re.match(r"music: saved groups: \d", e.text)]
    day = dt.timedelta(hours=24)
    for e in evs:
        if re.match(r"vchat: strip back|notes: the copy is whole|music: saved groups: \d", e.text):
            r.saw(e)
        if e.text.startswith("music: saved groups: not copied (no answer"):       # Puffs keeps its copy and asks again: only a whole day without is a fault
            r.saw(e)
            if evs[-1].at - e.at > day and not any(e.at < t <= e.at + day for t in groups):
                r.hit(e, "The Mac didn't answer for a day, so your saved speaker groups weren't refreshed (Puffs keeps its copy)")
        what = next((what for rx, what in FAULTS if re.match(rx, e.text)), "")
        if what:
            r.saw(e)
            r.hit(e, what)
    return r


@check("mac_reach")
def mac_reach(evs, r):
    return _each(evs, r, r"^mac address: |^light dot: .*Mac ", r"^mac address: lookup failed .*in (\d+) ms|light dot: .*Mac not",
                 "Puffs couldn't find the Mac on your Wi-Fi")


@check("talk_memory")
def talk_memory(evs, r, piece=300, free=900, minutes=10):
    """After a talk, at rest, the memory it used is back in one piece. Seen 31 Dec: the largest piece shrank with every talk
    and stayed small for as long as Puffs rested, with plenty free in all."""
    for boot in _boots(evs):
        talks, low, told = 0, None, False
        for e in boot:
            if e.text.startswith("live end:"):
                talks, low, told = talks + 1, None, False
            elif e.tick and talks:
                if e.tick["stage"] == "awake":
                    low = None
                    continue
                r.saw(e)
                r.numbers[e.build] = f"largest piece {e.tick['pblk']} KB at rest after {talks} talks"
                if e.tick["pblk"] >= piece or e.tick["psram"] < free:
                    low = None
                    continue
                low = low or e
                if not told and e.up - low.up >= minutes * 60:
                    told = True
                    r.hit(low, f"After {talks} talks the largest free piece stayed at {e.tick['pblk']} KB at rest, with {e.tick['psram']} KB free in all")
    return r


@check("talk_wifi")
def talk_wifi(evs, r):
    """Puffs never looks for or changes its access point from a talk's start to its end (31 Dec)."""
    for boot in _boots(evs):
        for e in boot:
            m = re.match(r"live call: .*lasted (\d+) s", e.text)
            if not m:
                continue
            r.saw(e)
            for w in boot:       # its lines come in batches, 2 s or so apart: the edges of the talk don't count
                if e.up - int(m[1]) + 2 < w.up < e.up - 2 and re.match(r"wifi: (moving from|joined|look .*result: moved)", w.text):
                    r.hit(w, "Puffs changed its access point in the middle of a talk")
                    break
    return r


@check("wifi")
def wifi(evs, r, weak=-80):
    per, run = {}, None
    for e in evs:
        if not e.tick or not e.tick["wifi"]:
            continue
        r.saw(e)
        per.setdefault(e.build, []).append(e.tick["rssi"])
        if e.tick["rssi"] <= weak:
            run = run or [e, e.at]
            run[1] = e.at
        elif run:
            if (run[1] - run[0].at).total_seconds() >= 600:
                r.hit(run[0], f"Weak Wi-Fi for {(run[1] - run[0].at).total_seconds() / 60:.0f} min ({weak} dBm or worse)")
            run = None
    if run and (run[1] - run[0].at).total_seconds() >= 600:
        r.hit(run[0], f"Weak Wi-Fi for {(run[1] - run[0].at).total_seconds() / 60:.0f} min ({weak} dBm or worse)")
    for b, v in per.items():
        r.numbers[b] = f"typical {statistics.median(v):.0f} dBm"
    return r


# what each screen should manage, from its own good runs (12-24 to 12-25); below it is a stutter you'd see
FPS_FLOOR = {"gallery page": 20, "gallery grow": 20, "alerts pull": 25, "alerts moving": 25, "sheet drawer": 25, "drawer big redraw": 25, "drawer small redraw": 25, "drawer closing": 25, "drawing wait": 25, "face cards open": 20, "face cards grow": 20, "face on a card": 13,
             "messages": 18, "camera player open": 20, "camera player close": 25, "panel settings": 25}


BIG_KPX = 630    # thousand pixels redrawn in each picture of an opening, seen 27 and 28 Dec: 544 to 785


def timings(evs):
    """-> (screen, fps, event) for every animation Puffs timed. The app drawer's openings are split by how much
    of the screen each picture redraws: the big ones run several fps lower, so a mix can't be compared between versions
    (28 Dec: "28 fps, was 36" was mostly that). Closings redraw little and are a third kind.
    From 08ec1ea4 on (28 Dec) the Alerts pull is timed from when it moves, its wait on a line of its own just before: a new name,
    so it isn't compared with older versions."""
    player, area, waits = False, None, set()
    for e in evs:
        m = re.match(r"drawer sheet: [\d.]+ fps, (\d+) kpx/fr", e.text)
        if m:
            area = (e.at, int(m[1]))
        if e.text.startswith("alerts pull wait:"):
            waits.add((e.build, e.boot))
        if re.match(r"pal: freed \(camera player\)", e.text):
            player = True
        elif re.match(r"pal: coming back \(camera player closed\)|boot \(", e.text):
            player = False
        m = re.match(r"(gallery: page|gallery: grow|alerts pull|sheet drawer|messages sheet|camera player open|camera player close|panel settings|drawing wait)"
                     r"[^\d]*?(?:on v\d: )?([\d.]+) fps", e.text)
        p = re.match(r"picker: (open|grow|live [\w-]+) ([\d.]+) fps", e.text)      # holding home to choose a face (29 Dec)
        if p and p[1] != "live drawing":                  # a drawing on its card is made for 5 fps
            yield {"open": "face cards open", "grow": "face cards grow"}.get(p[1], "face on a card"), float(p[2]), e
        if not m:
            continue
        name = {"gallery: page": "gallery page", "gallery: grow": "gallery grow", "messages sheet": "messages"}.get(m[1], m[1])
        if name == "alerts pull" and (e.build, e.boot) in waits:
            name = "alerts moving"
        if name == "sheet drawer" and area and 0 <= (e.at - area[0]).total_seconds() <= 2:
            name = "drawer closing" if "; close," in e.text else "drawer big redraw" if area[1] >= BIG_KPX else "drawer small redraw"
            area = None
            if " 0.0 fps" in e.text:
                continue                              # let go before anything moved
        if player and not name.startswith("camera player"):
            continue                                  # a video still playing underneath: only the test pass does that (25 Dec)
        yield name, float(m[2]), e


EMPTY_MS = 300            # an empty Gallery tile: up to 506 before 8a84cd85, 179 at most on it (29 Dec)
ALERTS_WAIT_MS = 150      # before an Alerts pull moves; it was 89 to 101 on 08ec1ea4


@check("speed")
def speed(evs, r):
    got, late, empty = {}, {}, {}
    for e in evs:
        m = re.match(r"alerts pull wait: (\d+) ms", e.text)
        if m and int(m[1]) > ALERTS_WAIT_MS:
            r.hit(e, f"Alerts waited {m[1]} ms before it moved, should be {ALERTS_WAIT_MS} or less")
        m = re.match(r"alerts rest made: \d+ cards in \d+ ms, (\d+) of them as they came into view", e.text)
        if m:
            late.setdefault(e.build, []).append((int(m[1]), e))
        m = re.match(r"gallery: scroll showed \d+ empty tiles, the longest for (\d+) ms", e.text)
        if m:
            empty.setdefault(e.build, []).append((int(m[1]), e))
    for v in empty.values():
        bad = [(ms, e) for ms, e in v if ms > EMPTY_MS]
        if len(bad) >= 3:
            r.hit(bad[-1][1], f"Gallery showed empty tiles for up to {max(ms for ms, _ in bad)} ms while scrolling ({len(bad)} of {len(v)} scrolls)")
    for v in late.values():
        bad = [e for n, e in v if n]
        if len(bad) >= 3 and 3 * len(bad) >= len(v):
            r.hit(bad[-1], f"Alerts cards were still being made as they came into view ({len(bad)} of {len(v)} openings)")
    for name, fps, e in timings(evs):
        r.saw(e)
        got.setdefault((e.build, name), []).append((fps, e))
    for (b, name), v in got.items():
        med = statistics.median(x for x, _ in v)
        if len(v) >= 3 and med < FPS_FLOOR[name]:
            r.hit(v[-1][1], f"{name.capitalize()} runs at {med:.0f} fps, should be {FPS_FLOOR[name]} or more ({len(v)} times)")
    for b in {b for b, _ in got}:
        slow = min(((statistics.median(x for x, _ in v), n) for (bb, n), v in got.items() if bb == b))
        r.numbers[b] = f"slowest screen: {slow[1]}, {slow[0]:.0f} fps"
    return r


@check("face_speed")
def face_speed(evs, r, slow=0.9):
    """Each face against the speed it was made for (every new face is measured on Puffs itself). The first loop
    after a face comes on is left out: Puffs may still be copying it. So is a loop the screen was dark in. Its size and settings are checked too."""
    loops, fresh, lit = {}, set(), None
    for e in evs:
        if re.match(r"panel (on|off)|wake$", e.text):
            lit = e
        m = re.match(r"face ([\w-]+): art .*?shown at (\d+)%(.*)", e.text)
        if m:
            fresh.add(m[1])
            r.saw(e)
            if "(automatic)" in m[3]:
                r.hit(e, f"{m[1]} came on without its own settings")
            elif m[2] != "100":
                r.hit(e, f"{m[1]} was shown at {m[2]}% of its size")
        m = re.match(r"pal: ([\w-]+) idle loop (\d+) ms \(target (\d+)\), (\d+) frames", e.text)
        if m and m[1] in fresh:
            fresh.discard(m[1])
        elif m and lit and lit.boot == e.boot and e.up - lit.up <= int(m[2]) / 1000 + 2:
            continue
        elif m and int(m[2]) and int(m[3]):
            loops.setdefault((e.build, m[1]), []).append((int(m[4]) * 1000 / int(m[2]), int(m[4]) * 1000 / int(m[3]), e))
    said = {}
    for (build, face), got in loops.items():
        if len(got) < 3:
            continue
        fps, made = statistics.median(g[0] for g in got), statistics.median(g[1] for g in got)
        r.saw(got[-1][2], len(got))
        said.setdefault(build, []).append(f"{face} {fps:.1f} of {made:.1f}")
        if fps < made * slow:
            r.hit(got[-1][2], f"{face} moves at {fps:.1f} fps, and was made for {made:.1f}")
    r.numbers = {b: "fps, measured of made for: " + ", ".join(sorted(x)) for b, x in said.items()}
    return r


SLOW_OK_MS = 40    # the safety timer stops a buzz about here; one that ran on past it got by the timer


@check("buzz")
def buzz(evs, r):
    """Quick taps are only counted (tick "taps N"); a buzz that went wrong gets a line of its own."""
    for e in evs:
        m = re.search(r"\btaps (\d+)", e.text) if e.tick else re.match(r"buzz: (\d+) named", e.text)
        if m and int(m[1]):
            r.saw(e, int(m[1]))
        m = re.match(r"buzz (cut short|slow|fault): (?:.*?want (\d+) ms took (\d+) ms)?", e.text)
        if m and not (m[1] == "slow" and m[2] and int(m[3]) - int(m[2]) <= SLOW_OK_MS):
            r.hit(e, {"cut short": "A buzz was cut short", "slow": f"A buzz meant to last {m[2]} ms ran {m[3]} ms" if m[2] else "A buzz ran long",
                      "fault": "The buzz motor reported a fault"}[m[1]])
        m = re.match(r"buzz held: .*? stopped by the watchdog at (\d+) ms", e.text)      # firmware f411290b on
        if m:
            r.hit(e, f"A buzz's stop came late, and the safety timer cut it at {m[1]} ms")
    return r


@check("battery")
def battery(evs, r, per_hour=3.0):
    """% an hour while resting off power, over 3 hours or more."""
    run = []

    def close():
        if len(run) > 30 and (run[-1].at - run[0].at).total_seconds() >= 3 * 3600 and run[0].tick["pct"] < 100:
            h = (run[-1].at - run[0].at).total_seconds() / 3600
            rate = (run[0].tick["pct"] - run[-1].tick["pct"]) / h
            r.saw(run[-1])
            r.numbers[run[-1].build] = f"{rate:.1f}% an hour over {h:.0f} h of rest"
            if rate > per_hour:
                r.hit(run[-1], f"Used {rate:.1f}% of the battery an hour while resting")
        run.clear()
    for e in evs:
        if not e.tick:
            continue
        ok = not e.tick["usb"] and not e.tick["chg"] and e.tick["stage"] != "awake"
        if run and (not ok or e.boot != run[-1].boot or e.tick["pct"] > run[-1].tick["pct"] + 5):
            close()
        if ok:
            run.append(e)
    close()
    return r


@check("log_trust")
def log_trust(evs, r, hole_s=75, late_min=40):
    """Puffs writes at least one line a minute, so a longer silence in one run of its clock is lost lines. A fresh hole
    may still fill: the Mac fetches the whole log again every 30 minutes (25 Dec: a 2 minute hole was whole later)."""
    _each(evs, r, r"^tick ", r"use log: (\d+) lines dropped", lambda m: f"{m[1]} log lines were lost, so a problem could hide there")
    for a, e in zip(evs, evs[1:]):
        if a.boot == e.boot and e.up - a.up > hole_s and evs[-1].at - e.at > dt.timedelta(minutes=late_min):
            r.hit(e, f"{e.up - a.up} s are missing from the log, so a problem could hide there")
    return r


def on_puffs(evs):
    """The version Puffs runs: the newest start's. The last line can be a late one from an older start."""
    b = max((e for e in evs if BOOT.match(e.text)), key=lambda e: e.at, default=evs[-1] if evs else None)
    return b.build if b else ""


def run(lines, since=None, until=None):
    """-> ({check: Result}, info). since, until: only events between them count (after
    their clocks are put right: a boot line can carry the wrong hour)."""
    evs, wrong = parse(lines)
    if since:
        evs = [e for e in evs if e.at >= since]
    if until:
        evs = [e for e in evs if e.at <= until]
    out = {n: f(evs, Result()) for n, f in CHECKS.items()}
    if wrong:
        for e in evs[-1:]:
            out["log_trust"].numbers[e.build] = f"{wrong} lines at start-up carried the wrong hour (put right here)"
    build = on_puffs(evs)
    info = {"lines": len(evs), "from": evs[0].at.strftime("%Y-%m-%d %H:%M") if evs else "", "to": evs[-1].at.strftime("%Y-%m-%d %H:%M") if evs else "",
            "build": build, "hours": round(sum(bool(e.tick) and e.build == build for e in evs) / 60, 1) if evs else 0,   # one tick a minute
            "builds": list(dict.fromkeys(e.build for e in evs))}
    return out, info
