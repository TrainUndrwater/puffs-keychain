#!/usr/bin/env python3
"""How smooth the keychain is in real use, per screen and per build (owner, 19 Dec 11:38 AM: "do you
actually mine logs from human usage ... If not, we should start doing it").

The keychain writes a line for every animation it times as you use it ("sheet messages on pals: 37.3
fps (...)", Voice strip's "vstrip: 58 fps (...)", "vpal: N fps") into battery.log; the bridge keeps a
copy on this Mac. Builds are told apart by the "ota: new build <hash>" lines and, since 19 Dec, the
build on every "boot (...) build <hash>" line (a USB flash too). Only screens seen on the newest build
are ranked: a screen that is gone (the honeycomb switcher, reverted 18 Dec) is listed apart with when
it was last seen, and never tops the list (19 Dec). Prints, per screen:
how many times it was seen, the median and the worst tenth (what a stutter feels like), per build,
and flags (with 3+ timings on each side) any screen whose median dropped 9% or more from the build before (a regression to fix) or
rose 9% or more (a speed-up that held in real use).

    tools/fps_report.py                     # ~/Documents/Puffs/Logs/puffs-battery.log
    tools/fps_report.py LOG [LOG...]
Since 20 Dec it also says how the vibration did (owner, 7:43 PM: watch the haptic logs as well as fps): per build, the
minutes' "buzz:" counts and every "buzz cut short / slow / fault" line.

    tools/fps_report.py --brief             # only the flags and the slowest screens (preflash prints this)
"""
import json
import re
import statistics
import sys
from pathlib import Path

DEFAULT = Path.home() / "Documents" / "Puffs" / "Logs" / "puffs-battery.log"
FPS = re.compile(r"^(\S+ \S+) \+\d+s (.+?): ([0-9.]+) fps\b")
BUILD = re.compile(r"ota: new build ([0-9a-f]{7,})|\bboot \(wake reason -?\d+\) build ([0-9a-f]{7,})")
SETTLE = re.compile(r"\bsettle ([0-9.]+) fps\b")
BUZZ = re.compile(r"\bbuzz: (\d+) named, (\d+) cut, (\d+) slow, (\d+) fault, (\d+) skipped, (\d+) dropped(?: \(\d+ stuck\))?, tap (\d+)-(\d+) ms, str (\d+)")
TAPS = re.compile(r"\btick .*\btaps (\d+)")
ODD = re.compile(r"^(\S+ \S+) \+\d+s (buzz (?:cut short|slow|fault): .+)")
CHANGE = 0.09
MIN_N = 3   # a change needs this many timings on each side (one open is noise)
# The feel to keep (27 Dec on 30441abf: the Faces switcher and the Gallery drag judged smooth): real-use medians that
# night. No later build may go more than CHANGE under these; other screens aim for them.
REFERENCE = {"pals glide": 47.0, "pals slide up": 36.0, "pals slide down": 90.0, "gallery page": 30.0, "gallery grow": 32.0}
REF_BUILD = "30441abf"


def parse(lines, last=None):
    """-> ({(screen, build): [fps, ...]}, builds in the order they appeared). last, if given a dict,
    gets each screen's last sighting: {screen: (time, build)}."""
    build, order, seen = "before", ["before"], {}
    for ln in lines:
        m = BUILD.search(ln)
        if m:
            build = (m.group(1) or m.group(2))[:7]
            if build not in order:
                order.append(build)
            continue
        m = FPS.match(ln)
        if m:
            names = [(m.group(2), m.group(3))]
            st = SETTLE.search(ln)   # the sheets' spring alone, after the finger lifts (19 Dec)
            if st and float(st.group(1)) > 0:
                names.append((m.group(2) + " (settle)", st.group(1)))
            for name, v in names:
                seen.setdefault((name, build), []).append(float(v))
                if last is not None:
                    last[name] = (m.group(1)[:16], build)
    return seen, order


def buzzes(lines):
    """Per build, in order: {build: {named, cut, slow, fault, skipped, dropped, taps, tap: [min, max], str: set, odd: [line]}}"""
    build, out = "before", {}
    for ln in lines:
        m = BUILD.search(ln)
        if m:
            build = (m.group(1) or m.group(2))[:7]
            continue
        b, t, o = BUZZ.search(ln), TAPS.search(ln), ODD.match(ln)
        if not (b or t or o):
            continue
        d = out.setdefault(build, dict.fromkeys(("named", "cut", "slow", "fault", "skipped", "dropped", "taps"), 0)
                           | {"tap": [], "str": set(), "odd": []})
        if t:
            d["taps"] += int(t.group(1))
        if o:
            d["odd"].append(f"{o.group(1)[5:]} {o.group(2)}")
        if b:
            v = [int(x) for x in b.groups()]
            for k, n in zip(("named", "cut", "slow", "fault", "skipped", "dropped"), v):
                d[k] += n
            if v[7]:
                d["tap"] = [min(d["tap"] + [v[6]]), max(d["tap"] + [v[7]])]
            d["str"].add(v[8])
    return out


def buzz_report(lines, brief=False):
    got = buzzes(lines)
    if not got:
        return "vibration: nothing in the log yet"
    build, d = list(got.items())[-1]
    bad = d["cut"] + d["slow"] + d["fault"] + d["dropped"]
    took = f", a tap's buzz {d['tap'][0]}-{d['tap'][1]} ms" if d["tap"] else ""
    s = [f"vibration on {build}: {'CHECK' if bad else 'fine'}: {d['taps']} taps and ticks, {d['named']} others; {d['cut']} cut short, "
         f"{d['slow']} slow, {d['fault']} faults, {d['dropped']} dropped, {d['skipped']} taps held back{took}"
         + (f", strength {'/'.join(map(str, sorted(d['str'])))}" if d["str"] else "")]
    return "\n".join(s + [f"  {o}" for o in d["odd"][-(3 if brief else 20):]])


LIVE = re.compile(r"^(\S+ \S+) \+\d+s live (call|end|mem): (.+)")
LIVE_LOW_KB = 15


def live_calls(lines):
    """Live voice calls, oldest first: {at, build, sound (ms to the first sound, 0: none), secs, low, blk (KB), why, gaps, lost, cuts}."""
    build, out, mem = "before", [], {}
    for ln in lines:
        m = BUILD.search(ln)
        if m:
            build = (m.group(1) or m.group(2))[:7]
            continue
        m = LIVE.match(ln)
        if not m:
            continue
        at, kind, rest = m.groups()
        if kind == "mem":      # comes first
            st = [(int(a), int(b)) for a, b in re.findall(r" \w+ (\d+)/(\d+)", rest)]
            mem = {"low": min(a for a, _ in st), "blk": min(b for _, b in st)} if st else {}
        elif kind == "call":
            n = re.search(r"sound (\d+) ms, lasted (\d+) s", rest)
            out.append({"at": at[:16], "build": build, "sound": int(n.group(1)) if n else 0, "secs": int(n.group(2)) if n else 0,
                        "low": None, "blk": None, "why": "?", "gaps": 0, "lost": 0, "cuts": 0} | mem)
            mem = {}
        elif out:
            n = re.match(r"gaps (\d+), lost (\d+) ms, cut-ins (\d+), (.+)", rest)
            if n:
                out[-1].update(gaps=int(n.group(1)), lost=int(n.group(2)), cuts=int(n.group(3)), why=n.group(4))
    return out


def live_costs(calls, records):
    """The Mac's own record of each call (live-calls.jsonl), matched to Puffs' by when it ended."""
    import datetime as dt
    macs = []
    for r in records:
        try:
            r = json.loads(r)
            macs.append((dt.datetime.fromisoformat(r["at"]).replace(tzinfo=None), float(r.get("usd") or 0)))
        except (ValueError, KeyError, TypeError):
            continue
    for c in calls:
        at = dt.datetime.strptime(c["at"], "%Y-%m-%d %H:%M")
        near = [(abs((t - at).total_seconds() - 30), t, u) for t, u in macs if abs((t - at).total_seconds() - 30) < 90]
        if near:
            c["usd"] = min(near)[2]
    return calls


def live_report(lines, brief=False, records=()):
    got = live_costs(live_calls(lines), records)
    if not got:
        return "live calls: none in the log yet"
    got = [c for c in got if c["build"] == got[-1]["build"]]
    heard = [c["sound"] for c in got if c["sound"]]
    lows = [c["low"] for c in got if c["low"] is not None]
    bad = [c for c in got if not c["sound"] or c["lost"] or (c["low"] is not None and c["low"] < LIVE_LOW_KB)]
    s = [f"live calls on {got[-1]['build']}: {'CHECK' if bad else 'fine'}: {len(got)} calls, {sum(c['secs'] for c in got)} s"
         + (f", first sound after {statistics.median(heard) / 1000:.1f} s" if heard else "")
         + (f", internal memory down to {min(lows)} KB" if lows else "")
         + (f", about ${sum(c.get('usd', 0) for c in got):.2f}" if any("usd" in c for c in got) else "")]
    return "\n".join(s + [f"  {c['at'][5:]} {c['secs']} s, first sound {c['sound']} ms, low {c['low']} KB, block {c['blk']} KB, "
                          f"lost {c['lost']} ms, {c['cuts']} cut-ins: {c['why']}" for c in (bad if brief else got)[-10:]])


def current(seen, order):
    """The newest build with any timing: the build in use (one just flashed has none yet)."""
    for b in reversed(order):
        if any(bb == b for _, bb in seen):
            return b
    return None


def low10(v):
    s = sorted(v)
    return s[max(0, (len(s) - 1) // 10)]


def flags(seen, order):
    """Per screen, the last two builds it was seen in: (screen, old, new, old median, new median)."""
    out = []
    for screen in sorted({s for s, _ in seen}):
        builds = [b for b in order if (screen, b) in seen]
        if len(builds) < 2:
            continue
        a, b = builds[-2], builds[-1]
        if len(seen[(screen, a)]) < MIN_N or len(seen[(screen, b)]) < MIN_N:
            continue
        ma, mb = statistics.median(seen[(screen, a)]), statistics.median(seen[(screen, b)])
        if ma > 0 and abs(mb - ma) / ma >= CHANGE:
            out.append((screen, a, b, ma, mb))
    return out


def below_reference(seen, cur):
    """(screen, median, reference) for each reference screen whose median on cur is more than CHANGE under it."""
    out = []
    for screen, ref in REFERENCE.items():
        v = seen.get((screen, cur))
        if v and statistics.median(v) < ref * (1 - CHANGE):
            out.append((screen, statistics.median(v), ref))
    return out


def report(seen, order, brief=False, last=None):
    rows = []
    if not seen:
        return "real-use fps: nothing timed in the log yet"
    cur = current(seen, order)
    live = {s for s, b in seen if b == cur}
    for screen, b, ma, mb in [(f[0], f[2], f[3], f[4]) for f in flags(seen, order) if f[0] in live]:
        word = "SLOWER" if mb < ma else "faster"
        rows.append(f"  {word}: {screen}: {ma:.0f} -> {mb:.0f} fps (median, build {b})")
    for screen, m, ref in below_reference(seen, cur):
        rows.append(f"  BELOW REFERENCE: {screen}: {m:.0f} fps, the floor is {ref:.0f} ({REF_BUILD}, reference)")
    slow = sorted(((s, seen[(s, cur)]) for s in live), key=lambda kv: statistics.median(kv[1]))
    shown = "the newest build" if order[-1] == cur else f"{cur}, the newest with timings (none yet on {order[-1]})"
    head = f"real-use fps on {shown} (median, worst tenth, times):"
    body = [f"  {s}: {statistics.median(v):.0f} fps, {low10(v):.0f}, x{len(v)}" for s, v in slow]
    gone = sorted({s for s, _ in seen} - live)
    if brief:
        body = body[:3]
        if gone:
            body.append(f"  ({len(gone)} screen(s) not seen on this build: not ranked)")
    if not brief:
        if gone:
            body.append("")
            body.append("not seen on this build (not ranked; gone, or not used since):")
            for s in gone:
                t, b = (last or {}).get(s, ("?", max((bb for ss, bb in seen if ss == s), key=order.index)))
                body.append(f"  {s}: last seen {t} (build {b})")
        body.append("")
        body.append("per build:")
        for s in sorted({s for s, _ in seen}):
            parts = [f"{b} {statistics.median(seen[(s, b)]):.0f} (x{len(seen[(s, b)])})" for b in order if (s, b) in seen]
            body.append(f"  {s}: " + ", ".join(parts))
    return "\n".join(([ "real-use fps changes:"] + rows if rows else []) + [head] + body)


OPENAI_NET_MS = 1000


def openai_report(calls=(), asks=(), brief=False):
    """OpenAI's own numbers for each request, in calls (live-calls.jsonl) and outside them (openai-requests.jsonl):
    what it refused, limits nearly used up, and time lost on the network rather than at OpenAI."""
    rows, events = [], []
    for ln in calls:
        try:
            c = json.loads(ln)
            at = c["at"][5:16]
            rows += [(at, r) for r in (c.get("requests") or []) + [r for k in c.get("lookups") or [] for r in k.get("requests") or []]]
            events += [(at, e) for e in c.get("error_events") or []]
        except (ValueError, KeyError, TypeError, AttributeError):
            continue
    for ln in asks:
        try:
            r = json.loads(ln)
            rows.append((r["at"][5:16], {"for": r.get("model") or "ask", **r}))
        except (ValueError, KeyError, TypeError):
            continue
    if not rows and not events:
        return "OpenAI requests: none in the log yet"
    odd = [f"{at} error in the call: {e.get('code') or e.get('type') or 'error'}" for at, e in events]
    for at, r in rows:
        why, lim = [], r.get("limits") or {}
        if r.get("status") == 429:
            why.append("over the rate limit (429)")
        if r.get("error"):
            why.append(f"error {r['error']}")
        for k, left in lim.items():
            most = lim.get(k.replace("remaining_", "limit_", 1))
            if k.startswith("remaining_") and isinstance(left, int) and isinstance(most, int) and left * 10 < most:
                why.append(f"{k[10:]} nearly used up, {left} of {most} left")
        if isinstance(r.get("openai_ms"), (int, float)) and (r.get("ms") or 0) - r["openai_ms"] > OPENAI_NET_MS:
            why.append(f"{r['ms'] - r['openai_ms']} ms on the network")
        if why:
            odd.append(f"{at} {r.get('for')}: {', '.join(why)} ({r.get('req') or 'no id'})")
    own = [r["openai_ms"] for _, r in rows if isinstance(r.get("openai_ms"), (int, float))]
    s = [f"OpenAI requests: {'CHECK' if odd else 'fine'}: {len(rows)}, {len(odd)} to look at"
         + (f", OpenAI's own time {statistics.median(own):.0f} ms typical, {max(own):.0f} worst" if own else "")]
    return "\n".join(s + [f"  {o}" for o in odd[-(3 if brief else 20):]])


def main(argv):
    brief = "--brief" in argv
    paths = [Path(a) for a in argv if not a.startswith("--")] or [DEFAULT]
    lines = []
    for p in paths:
        if p.exists():
            lines += p.read_text(errors="replace").splitlines()
    last = {}
    seen, order = parse(lines, last)
    print(report(seen, order, brief=brief, last=last))
    print(buzz_report(lines, brief=brief))
    calls, asks = (p.read_text(errors="replace").splitlines() if p.exists() else ()
                   for p in (DEFAULT.parent / "live-calls.jsonl", DEFAULT.parent / "openai-requests.jsonl"))
    print(live_report(lines, brief=brief, records=calls))
    print(openai_report(calls, asks, brief=brief))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
