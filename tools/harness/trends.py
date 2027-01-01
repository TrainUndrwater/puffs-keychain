"""Is Puffs slowly getting worse? One row per day, version and mode:

use        real use
test       the silent run: the same steps every time, so versions compare best here

The rows are kept in trends.json for longer than Puffs' log reaches back. A row already kept is replaced only by
one that saw more minutes (the start of the log falls off as it grows).
"""
import json
import statistics
from pathlib import Path

import logwatch

MODES = ("use", "test")
MIN_N = 3          # timings a version needs before its speed counts
MIN_HOURS = 2      # hours a version needs before its memory counts
SKIP = {b[:7] for b in json.loads(Path(__file__).with_name("bugs.json").read_text()).get("test_builds", [])}    # test images, put on Puffs only to compare
BACK = 5           # versions to compare with
SLOWER = 0.85      # 15% under what the last versions did
NAMES = {"gallery page": "Gallery swipe", "gallery grow": "Gallery picture opening", "drawing wait": "Waiting for a drawing", "face cards open": "Choosing a face, opening",
         "face cards grow": "Choosing a face, growing back", "face on a card": "A face moving on its card", "alerts pull": "Alerts opening", "alerts moving": "Alerts opening, once it moves", "sheet drawer": "App drawer",
         "drawer big redraw": "App drawer opening, most of the screen redrawn", "drawer small redraw": "App drawer opening, less redrawn",
         "drawer closing": "App drawer closing",
         "messages": "Messages opening", "camera player open": "Camera player opening", "camera player close": "Camera player closing",
         "panel settings": "Settings opening", "camera video": "Camera video", "gallery video": "Animated Gallery picture"}


def modes(evs):
    out, on_test, boot = [], False, None
    for e in evs:
        if e.boot != boot:
            boot, on_test = e.boot, False
        on_test = on_test or e.text.startswith("st begin")
        out.append("test" if on_test else "use")
        on_test = on_test and not e.text.startswith(("st end", "st aborted"))
    return out


def rows(evs):
    raw, order = {}, []
    mode = dict(zip(map(id, evs), modes(evs)))

    def row(e):
        k = (e.at.strftime("%Y-%m-%d"), e.build, mode[id(e)])
        if k not in raw:
            order.append(k)
        return raw.setdefault(k, {"awake": 0, "rest": 0, "low": [], "free": [], "piece": [], "wifi": [], "fps": {}})
    for e in evs:
        if e.tick:
            r = row(e)
            t = e.tick
            r["awake" if t["stage"] not in ("zzz", "dot") else "rest"] += 1        # one tick a minute
            r["low"].append(t["low"])
            r["piece"].append(t["pblk"])
            if t["stage"] in ("zzz", "dot"):
                r["free"].append(t["iram"])
            if t["wifi"]:
                r["wifi"].append(t["rssi"])
    got = list(logwatch.timings(evs))
    got += [("gallery video" if drawing else "camera video", fps, e) for drawing, frames, fps, e in logwatch.clips(evs)
            if drawing or not logwatch.first_play(evs, e, frames)]
    for name, fps, e in got:
        row(e)["fps"].setdefault(name, []).append(fps)
    out = []
    for k in order:
        r = raw[k]
        med = lambda v: round(statistics.median(v), 1) if v else None          # noqa: E731
        out.append({"day": k[0], "build": k[1], "mode": k[2], "awake": r["awake"], "rest": r["rest"], "low": min(r["low"]) if r["low"] else None,
                    "free": med(r["free"]), "piece": med(r["piece"]), "noroom": sum(x < logwatch.FULL_PICTURE_KB for x in r["piece"]),
                    "wifi": med(r["wifi"]), "fps": {n: sorted(v) for n, v in r["fps"].items()}})
    return out


def merge(kept, new_rows):
    by = {(r["day"], r["build"], r["mode"]): r for r in kept.get("rows", [])}
    for r in new_rows:
        k = (r["day"], r["build"], r["mode"])
        size = lambda x: (x["awake"] + x["rest"], sum(map(len, x["fps"].values())))   # noqa: E731
        if k not in by or size(r) >= size(by[k]):
            by.pop(k, None)
            by[k] = r
    return {"rows": list(by.values()), "noted": dict(kept.get("noted", {}))}


def versions(kept, mode):
    """-> [{build, hours, low, free, piece, noroom %, wifi, fps: {screen: [median, times]}}], oldest first."""
    by = {}
    for r in kept["rows"]:
        if r["mode"] == mode:
            by.setdefault(r["build"], []).append(r)
    out = []
    for b in SKIP:
        by.pop(b, None)
    by.pop("unknown", None)               # the start of the log, before its first boot line
    for b, rs in by.items():
        mins = sum(r["awake"] + r["rest"] for r in rs)

        def mid(k):
            v = sorted((r[k], r["awake"] + r["rest"]) for r in rs if r[k] is not None)
            half, run = sum(n for _, n in v) / 2, 0
            for x, n in v:
                run += n
                if run >= half:
                    return x
            return None
        fps = {}
        for r in rs:
            for n, v in r["fps"].items():
                fps.setdefault(n, []).extend(v)
        lows = [r["low"] for r in rs if r["low"] is not None]
        out.append({"build": b, "day": rs[-1]["day"], "hours": round(mins / 60, 1), "awake": sum(r["awake"] for r in rs), "low": min(lows) if lows else None, "free": mid("free"),
                    "piece": mid("piece"), "noroom": round(100 * sum(r["noroom"] for r in rs) / mins) if mins else None, "wifi": mid("wifi"),
                    "fps": {n: [round(statistics.median(v), 1), len(v)] for n, v in fps.items()}})
    return out


def worse(kept, build):
    """-> sentences: what this version does worse than the ones before it, real use with real use, silent run with silent run."""
    out = []
    for mode in MODES:
        vs = versions(kept, mode)
        cur = next((v for v in vs if v["build"] == build), None)
        if not cur:
            continue
        before, where = [v for v in vs[:vs.index(cur)]], {"use": "in real use", "test": "in the silent run"}[mode]
        for n, (fps, times) in sorted(cur["fps"].items()):
            old = [v["fps"][n][0] for v in before if n in v["fps"] and v["fps"][n][1] >= MIN_N][-BACK:]
            if times >= MIN_N and old and fps < SLOWER * statistics.median(old):
                out.append(f"{NAMES[n]} is slower {where}: {fps:.0f} fps, was {statistics.median(old):.0f}")
        if cur["hours"] < MIN_HOURS or mode == "test":
            continue
        full = [v for v in before if v["hours"] >= MIN_HOURS][-BACK:]
        old = [v["free"] for v in full if v["free"] is not None]
        if old and cur["free"] is not None and cur["free"] < statistics.median(old) - 8:
            out.append(f"Less working memory free at rest {where}: {cur['free']:.0f} KB, was {statistics.median(old):.0f}")
        old = [v["piece"] for v in full if v["piece"] is not None]
        if old and cur["piece"] < 0.7 * statistics.median(old):
            out.append(f"Picture memory is in smaller pieces {where}: {cur['piece']:.0f} KB, was {statistics.median(old):.0f}")
    return out


def load(out):
    f = Path(out) / "trends.json"
    return json.loads(f.read_text()) if f.exists() else {"rows": []}


def save(out, kept):
    (Path(out) / "trends.json").write_text(json.dumps(kept))


def check(kept, evs, r):
    """A Result for the bug list. The first day something is worse is only a note; a second day running makes it a bug."""
    if not evs:
        return r
    cur = evs[-1]
    day, now = cur.at.strftime("%Y-%m-%d"), worse(kept, cur.build)
    r.saw(cur, sum(x[1] for m in MODES for v in versions(kept, m) if v["build"] == cur.build for x in v["fps"].values()))
    first = {w.split(":")[0]: kept.get("noted", {}).get(w.split(":")[0], day) for w in now}
    kept["noted"] = first
    for w in now:
        if first[w.split(":")[0]] < day:
            r.hit(cur, w)
    new = [w for w in now if first[w.split(":")[0]] == day]
    if new:
        r.numbers[cur.build] = "Only a note so far: " + "; ".join(new)
    return r


def page(kept):
    """What the page shows: the last versions in a row, in real use and in the silent run."""
    return {"names": NAMES, "test": versions(kept, "test")[-12:], "use": versions(kept, "use")[-12:]}
