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
    tools/fps_report.py --brief             # only the flags and the slowest screens (preflash prints this)
"""
import re
import statistics
import sys
from pathlib import Path

DEFAULT = Path.home() / "Documents" / "Puffs" / "Logs" / "puffs-battery.log"
FPS = re.compile(r"^(\S+ \S+) \+\d+s (.+?): ([0-9.]+) fps\b")
BUILD = re.compile(r"ota: new build ([0-9a-f]{7,})|\bboot \(wake reason -?\d+\) build ([0-9a-f]{7,})")
SETTLE = re.compile(r"\bsettle ([0-9.]+) fps\b")
CHANGE = 0.09
MIN_N = 3   # a change needs this many timings on each side (one open is noise)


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


def report(seen, order, brief=False, last=None):
    rows = []
    if not seen:
        return "real-use fps: nothing timed in the log yet"
    cur = current(seen, order)
    live = {s for s, b in seen if b == cur}
    for screen, b, ma, mb in [(f[0], f[2], f[3], f[4]) for f in flags(seen, order) if f[0] in live]:
        word = "SLOWER" if mb < ma else "faster"
        rows.append(f"  {word}: {screen}: {ma:.0f} -> {mb:.0f} fps (median, build {b})")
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
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
