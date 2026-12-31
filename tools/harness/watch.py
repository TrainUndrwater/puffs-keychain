"""Stutters and short memory, looked for every hour: each new cause starts one investigation, with nobody having to report it.

    python3 -B tools/harness/watch.py                     what is new since the last look: one investigation per cause
    python3 -B tools/harness/watch.py fixed "KEY" --build COMMIT --note "..."      it opens again if it happens on a later start
    python3 -B tools/harness/watch.py again "KEY" --note "..."      not fixed, cause unknown: the next time is investigated again
    python3 -B tools/harness/watch.py list

Only the log is read: nothing runs on Puffs, so the check itself can't make it stutter. What counts:
stutter        one picture of a movement took 150 ms or more to draw (that moment is under 7 fps), or the whole movement ran at
               7 fps or less because of drawing, or no new picture came for 150 ms ("gap", in versions since 29 Dec). Not the wait before a movement's first picture, nor a finger that barely moved,
               nor camera clips and moving drawings (made for 5 to 10 fps; "camera_clip" watches those).
sound          a gap in the listening chime, or something written in between its pieces, or 10 or more gaps in Puffs' voice.
fast memory    under 20 KB free, or no piece of 12 KB (General Firmware's goal).
slow memory    a picture-size ask (100 KB or more) was refused and still wouldn't fit after the rescue, or no
               piece of 200 KB is left, or Alerts had no room for its picture and was drawn live. Not a picture-size ask
               to fast memory: that's our own screenshot, and it takes strips instead.
Things within 90 s of each other are one moment. A cause already open is counted, not opened again.
"""
import argparse
import datetime as dt
import hashlib
import json
import re
import sys
from pathlib import Path
from zoneinfo import ZoneInfo

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import logwatch  # noqa: E402
import puffs_run  # noqa: E402

SLOW_PICTURE_MS, LOW_FPS = 150, 7      # the first also for a wait between two pictures
FAST_FREE_KB, FAST_PIECE_KB = 20, 12
SLOW_PIECE_KB, BIG_ASK = 200, 100_000
VOICE_GAPS, CHIME_OVER = 10, 1.1
MOMENT_S = 90
KEEP_DAYS = 4
STATE = HERE.parents[1] / "build/harness/watch.json"
MOVED = re.compile(r"([a-z][a-z :]*?): ([\d.]+) fps, \d+ kpx/fr \((\d+) frames in (\d+) ms, max (\d+) ms, first (-?\d+) ms; render (\d+) ms(?:.*?, gap (\d+) ms)?")
OWN_LIMIT = ("camera clip", "gallery video", "face loop", "faces preview")      # made for 5 to 15 fps
MEM = re.compile(r"internal free (\d+) low \d+ largest (\d+) KB; PSRAM free (\d+) largest (\d+) KB")
REFUSED = re.compile(r"psram rescue: \d+ failed allocs \(last (\d+) B\).*?largest (\d+) KB")


def memory(e):
    """-> (fast free, fast piece, slow free, slow piece) in KB, or None."""
    if e.tick:
        return e.tick["iram"], e.tick["blk"], e.tick["psram"], e.tick["pblk"]
    m = MEM.search(e.text)
    return tuple(map(int, m.groups())) if m else None


def judge(e):
    """-> [(cause, what happened)] for one log line."""
    out = []
    m = MOVED.match(e.text)
    if m and m[1] not in OWN_LIMIT:
        fps, frames, ms, worst, first, drawing, gap = float(m[2]), *(int(x or 0) for x in m.groups()[2:])
        if worst >= SLOW_PICTURE_MS and worst != first:
            out.append((f"stutter: {m[1]}", f"{m[1]} stood still for {worst} ms while moving ({fps:.0f} fps over all)"))
        elif gap >= SLOW_PICTURE_MS:
            out.append((f"stutter: {m[1]}", f"{m[1]} had no new picture for {gap} ms while moving ({fps:.0f} fps over all, slowest picture {worst} ms)"))
        elif frames >= 2 and fps <= LOW_FPS and 2 * drawing >= ms:
            out.append((f"stutter: {m[1]}", f"{m[1]} ran at {fps:.0f} fps"))
    m = re.match(r"picker: (open|grow|drag|glide) ([\d.]+) fps \((\d+) in", e.text)        # choosing a face: a line of its own kind
    if m and int(m[3]) >= 2 and float(m[2]) <= LOW_FPS:
        out.append(("stutter: choosing a face", f"choosing a face, {m[1]}: {float(m[2]):.0f} fps"))
    m = re.match(r"chime: \d+ pieces, gaps (\d+)", e.text)
    if m and int(m[1]):
        out.append(("sound: chime", f"the listening chime had {m[1]} gaps"))
    m = re.match(r"chime: .*written in (\d+) of (\d+) ms", e.text)       # since bedd2f5d: "gaps 0" can't show a cut-in
    if m and int(m[1]) > CHIME_OVER * int(m[2]):
        out.append(("sound: chime", f"the listening chime took {m[1]} ms to play {m[2]}: something cut in"))
    if re.match(r"alerts pull begins.*no room for its picture", e.text):
        out.append(("alerts drawn live", "Alerts had no room for its picture and was drawn live"))
    m = re.match(r"live end: gaps (\d+)", e.text)
    if m and int(m[1]) >= VOICE_GAPS:
        out.append(("sound: voice", f"Puffs' voice had {m[1]} gaps"))
    mem = memory(e)
    if mem and (mem[0] < FAST_FREE_KB or 0 < mem[1] < FAST_PIECE_KB):
        out.append(("fast memory", f"fast memory down to {mem[0]} KB, largest piece {mem[1]} KB"))
    if mem and mem[3] < SLOW_PIECE_KB:
        out.append(("slow memory", f"slow memory's largest piece {mem[3]} KB, {mem[2]} KB free in all"))
    m = REFUSED.match(e.text)
    if m and int(m[1]) >= BIG_ASK and int(m[1]) > int(m[2]) * 1024:      # with a big enough piece after the rescue, it got its memory
        out.append(("slow memory", f"slow memory had no piece of {int(m[1]) // 1024} KB (largest {m[2]} KB)"))
    return out


def ours(evs):
    """The lines of our own making: the silent run, practice calls and screenshots."""
    out, on, boot, sim = set(), False, None, None
    for e in evs:
        if e.boot != boot:
            boot, on, sim = e.boot, False, None
        on = on or e.text.startswith("st begin")
        if "callsim" in e.text:
            sim = e.at
        if on or (sim and (e.at - sim).total_seconds() < MOMENT_S):
            out.add(id(e))
        on = on and not e.text.startswith(("st end", "st aborted"))
    for e, after in zip(evs, evs[1:]):
        if REFUSED.match(e.text) and e.boot == after.boot and re.match(r"psram rescue: last failed ask internal;.* psram 0 ", after.text):
            out.add(id(e))
    return out


def sha(text):
    return hashlib.sha1(text.encode()).hexdigest()[:12]


def moments(evs):
    """-> [{at, build, causes: {cause: [what, ...]}, memory}], oldest first. Our own tests are left out."""
    out, mem, skip = [], None, ours(evs)
    builds = {"unknown", *(e.build for e in evs)}        # until 30 Dec a line was known by its version, and a late line got the wrong one
    for e in evs:
        mem = memory(e) or mem
        found = [] if id(e) in skip else judge(e)
        if not found:
            continue
        if not out or e.boot != out[-1]["boot"] or (e.at - out[-1]["last"]).total_seconds() > MOMENT_S:
            out.append({"at": e.at, "last": e.at, "boot": e.boot, "build": e.build, "causes": {}, "memory": mem, "lines": [], "was": []})
        now = out[-1]
        now["last"] = e.at
        now["lines"].append(sha(f"{e.at} {e.text}"))
        now["was"].append({sha(f"{b} {e.up} {e.text}") for b in builds})
        for cause, what in found:
            now["causes"].setdefault(cause, []).append(what)
    return out


def check(evs, r):
    """The same moments for the daily page."""
    for e in evs:
        if MOVED.match(e.text) or memory(e):
            r.saw(e)
    for m in moments(evs):
        for whats in m["causes"].values():
            r.hits.append((m["at"].strftime("%Y-%m-%d %H:%M"), m["build"], whats[0][0].upper() + whats[0][1:]))
    return r


def look(state, evs, now):
    """-> the moments that need an investigation, and the state after this look. Every line of today and yesterday is looked
    at each time, so one that arrives late still counts, and one already counted doesn't count again."""
    since = dt.datetime.combine(now.date() - dt.timedelta(days=1), dt.time())
    seen, causes, new = state.setdefault("seen", {}), state.setdefault("causes", {}), []
    for m in moments(evs):
        had = [x in seen or not was.isdisjoint(seen) for x, was in zip(m["lines"], m["was"])]
        if all(had) or m["last"] < since:
            continue
        fresh = not any(had)
        for x in m["lines"]:
            seen[x] = now.strftime("%Y-%m-%d")
        opened = []
        for cause, whats in m["causes"].items():
            i = causes.get(cause)
            if not i or (i["status"] != "open" and m["at"].strftime("%Y-%m-%d %H:%M") > i["fixed"]):
                causes[cause] = i = {"status": "open", "opened": now.strftime("%Y-%m-%d %H:%M"), "times": 0, "came_back": i["came_back"] + 1 if i else 0,
                                     "note": i["note"] if i else ""}
                opened.append(cause)
            if i["status"] == "open" and (fresh or cause in opened):
                i["times"] += 1
                if m["at"].strftime("%Y-%m-%d %H:%M") >= i.get("last", ""):      # a late line can be older than the last one told
                    i.update(last=m["at"].strftime("%Y-%m-%d %H:%M"), build=m["build"], what=whats[0])
        if opened:
            new.append(dict(m, opened=opened))
    old = (now - dt.timedelta(days=KEEP_DAYS)).strftime("%Y-%m-%d")
    state["seen"] = {k: v for k, v in seen.items() if v >= old}
    state["looked"] = now.strftime("%Y-%m-%d %H:%M")
    return new


def main(argv=None):
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("what", nargs="?", default="look", choices=["look", "list", "fixed", "again", "note"])
    a.add_argument("cause", nargs="?", default="")
    a.add_argument("--build", default="")
    a.add_argument("--note", default="")
    a.add_argument("--log", default="")
    a.add_argument("--state", default=str(STATE))
    o = a.parse_args(argv)
    f = Path(o.state)
    state = json.loads(f.read_text()) if f.exists() else {}
    now = dt.datetime.now(ZoneInfo("America/Los_Angeles")).replace(tzinfo=None)      # as in Puffs' log: this may run in UTC
    if o.what in ("fixed", "again", "note"):
        if o.cause not in state.get("causes", {}):
            a.error("no such cause: " + (", ".join(state.get("causes", {})) or "none is open"))
        i = state["causes"][o.cause]
        i["note"] = o.note or i["note"]
        if o.what != "note":
            i.update(status=o.what, fixed=now.strftime("%Y-%m-%d %H:%M"), fixed_in=o.build)
    elif o.what == "look":
        lines = puffs_run.log_lines(o.log, days=2, now=now) if not o.log or Path(o.log).exists() else None
        if lines is None:
            print("Puffs' log can't be read here")
            return 2
        evs = logwatch.parse(lines)[0]
        new = look(state, evs, now)
        for m in new:
            print(f"INVESTIGATE {m['at']:%Y-%m-%d %H:%M:%S} to {m['last']:%H:%M:%S} on {m['build']}: {', '.join(m['opened'])}")
            for cause, whats in m["causes"].items():
                for w in list(dict.fromkeys(whats))[:4]:
                    print(f"    {cause}: {w}")
            if m["memory"]:
                print("    memory then: fast {} KB free, piece {}; slow {} KB free, piece {}".format(*m["memory"]))
        print(f"{len(new)} new; log up to {evs[-1].at:%Y-%m-%d %H:%M}, on {logwatch.on_puffs(evs)}" if evs else "the log is empty")
    if o.what == "list":
        for k, i in state.get("causes", {}).items():
            print(f"{i['status']:6}{k}: {i.get('what', '')} ({i['times']} times, last {i.get('last', '')} on {i.get('build', '')}) {i['note']}")
        return 0
    f.parent.mkdir(parents=True, exist_ok=True)
    f.write_text(json.dumps(state, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
