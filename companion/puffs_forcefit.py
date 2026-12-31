"""Force's rule, fitted again as presses come in (29 Dec).

Puffs keeps every press on its card (train.log, train.old: firmware/main/touch_sig.c). This takes over what's new, and when a
Teach run ended or five more were marked it fits the SAME two numbers again, the signal's climb and the finger's shift, over
every marked press. Each press is judged by the numbers found without it. The new ones are used only if they beat the present
ones on all of them, with no more false pops. Unmarked presses are kept and never used. The numbers go to Puffs in the answer to
its log (/batlog, "ok force 80 60 0"), till its log says it took them; Puffs checks the limits as well."""
import json
import math
import re
import struct
import threading
from pathlib import Path

FOLDER = Path.home() / "Documents" / "Puffs" / "Force"
START = {"climb": 80, "shift": 60, "now": 0}       # thousandths, tenths of a px (touch_sig_logic.h)
CLIMBS = range(50, 201, 10)
SHIFTS = range(30, 151, 5)
NOWS = range(1500, 6001, 50)            # how high the first full stretch is: a push made right as it lands (0: not used)
NOW_MS = 300                             # it gets there this soon after the first full stretch ...
STILL_MS, STILL_PX = 150, 5              # ... and stays where it is: a firm swipe that starts slowly doesn't
FEW = 5                                  # that one finds this many pushes the climb misses, or it stays off
CLEAR = 1.2                              # ... and is this far over the highest hold or light touch
MOST = 500                               # the newest marked ones
ENOUGH = 5
FROM_MS, MEAN_MS, WIN_MS, CLIMB_MS, FIRM, KEEP = 300, 40, 200, 100, 400, 32
MOVE_PX, SWIPE_PX, LAND_MS = 46, 174, 150
ROUND = ("push", "firmpush", "now", "hold", "tap", "slide")   # Teach of 30 Dec, with whole maps: looked at by hand first, so it never moves the rule by itself
MARKED = ("push", "hold", "click", "now", "tap")   # now: a push right as it lands; tap: a light touch
HOME = ("opened", "slip", "held", "none", "moved")  # home: a push opened it; left at once; opened by time (till 30 Dec, 7:30 AM); nothing came of it. Weak: only looked at
AGAIN_S, AGAIN_PX = 2, 60                # pressed again this soon, and this near
_lock = threading.Lock()


def parse(line: str) -> dict | None:
    """A line of train.log, whole and sane, or None."""
    w = line.split()
    if len(w) < 9 or w[0] != "v1" or w[3] not in ("teach", "practice", "home", "round") or w[4] not in (*(HOME if w[3] == "home" else ROUND if w[3] == "round" else MARKED), "free", "again", "unmarked"):
        return None
    try:
        at, ms, click, pop, n = int(w[1]), *map(int, w[5:9])
        if not 5 <= n <= 640 or len(w) != 9 + n or not 0 < ms <= 11000:
            return None
        t = total = x = y = 0
        reads = []
        for step in w[9:]:
            a, b, c, d = map(int, step.split(","))
            if reads and a <= 0:
                return None
            t, total, x, y = t + a, total + b, x + c, y + d
            if not (0 <= t <= 11000 and 0 <= total <= 65535 and -50 <= x <= 520 and -50 <= y <= 520):
                return None
            reads.append((t, total, x, y))
    except ValueError:
        return None
    return {"at": at, "build": w[2], "where": w[3], "what": w[4], "ms": ms, "click": click, "pop": pop, "reads": reads}


def missed(presses: list) -> list:
    """Home's presses that came to nothing, with one at the same place within AGAIN_S that did pop: probably missed pushes (weak)."""
    home, out = [p for p in presses if p["where"] == "home"], []
    for a, b in zip(home, home[1:]):
        gap = b["at"] - b["ms"] / 1000 - a["at"]
        (x0, y0), (x1, y1) = a["reads"][0][2:], b["reads"][0][2:]
        if a["what"] == "none" and b["what"] == "opened" and -1 <= gap <= AGAIN_S and math.hypot(x1 - x0, y1 - y0) <= AGAIN_PX:
            out.append(a)
    return out


def signs(reads: list) -> list:
    """(climb, shift) at each read, as tr_feed in touch_sig_logic.c has them; none where it couldn't pop."""
    out, kept = [], []                   # kept: (ms, total, mean or 0, x, y)
    x0, y0 = reads[0][2:]
    for ms, total, x, y in reads:
        away = math.hypot(x - x0, y - y0)
        if away > SWIPE_PX or (ms <= LAND_MS and away > MOVE_PX):
            return out                   # a swipe, or it moved as it landed: nothing pops any more
        kept = kept[-(KEEP - 1):] + [[ms, total, 0, x, y]]
        if ms < FROM_MS:
            continue
        near = []
        for k in reversed(kept):
            if k[0] < FROM_MS or ms - k[0] > MEAN_MS:
                break
            near.append(k)
        if ms - near[-1][0] < MEAN_MS * 7 // 10:
            continue
        mean = max(1, sum(k[1] for k in near) // len(near))
        kept[-1][2] = mean
        low, then = mean, kept[-1]
        for k in reversed(kept[:-1]):
            if not k[2] or ms - k[0] > WIN_MS:
                break
            if ms - k[0] <= CLIMB_MS and k[2] < low:
                low = k[2]
            then = k
        out.append((1000 * (mean - low) // max(low, FIRM), 10 * math.hypot(x - then[3], y - then[4])))
    return out


def first(reads: list) -> int:
    """The highest full stretch within NOW_MS of the first one, the finger still, as tr_feed has it; 0: too short, or it slid."""
    x0, y0 = reads[0][2:]
    top, near, begun, kept = 0, [], None, []
    for ms, total, x, y in reads:
        away = math.hypot(x - x0, y - y0)
        kept = kept[-(KEEP - 1):] + [(ms, x, y)]
        if (begun is not None and ms > begun + NOW_MS) or away > SWIPE_PX or (ms <= LAND_MS and away > MOVE_PX):
            break
        if ms >= FROM_MS:
            near = [k for k in near if ms - k[0] <= MEAN_MS] + [(ms, total)]
            if ms - near[0][0] >= MEAN_MS * 7 // 10:
                begun = ms if begun is None else begun
                if all(math.hypot(x - b, y - c) < STILL_PX for a, b, c in kept if ms - a <= STILL_MS):
                    top = max(top, sum(k[1] for k in near) // len(near))
    return 0 if any(math.hypot(r[2] - x0, r[3] - y0) > MOVE_PX for r in reads if r[0] <= LAND_MS) else top


def pops(sg: list, climb: int, shift: int) -> bool:
    return any(c >= climb and s >= shift for c, s in sg)


def fit_now(presses: list, rule: dict) -> dict:
    """The height for pushes made right as they land: well clear (CLEAR) of the highest a hold or a light touch ever landed, so
    one more of those raises it. On only while it finds FEW pushes the climb misses, and, each hold and light touch judged by a
    height set without it, the two together pop on no more of them than the climb alone does (29 Dec 7:36 PM: on rounds it hadn't
    seen, 44 of 84 pushes became 56 with none of 36 others popping; a small logistic model popped on 7)."""
    was = rule.get("now", 0)
    seen = [(p["what"], first(p["reads"]), pops(signs(p["reads"]), rule["climb"], rule["shift"])) for p in presses]
    push = [(v, c) for w, v, c in seen if w in ("push", "now")]
    rest = [(v, c) for w, v, c in seen if w in ("hold", "click", "tap")]

    def clear(vs):
        return max(NOWS[0], math.ceil(max(vs, default=0) * CLEAR / 10) * 10)
    n = clear([v for v, _ in rest])
    missed = [v for v, c in push if not c]
    gain = sum(v >= n for v in missed)
    false = sum(c or v >= clear([r[0] for r in rest[:i] + rest[i + 1:]]) for i, (v, c) in enumerate(rest))
    had = sum(c for _, c in rest)
    good = len(rest) >= FEW and gain >= FEW and false <= had and n <= NOWS[-1]
    return {"now": n if good else 0, "was": was, "asked": len(missed), "hits": gain, "false": false, "had": had, "good": good}


def fit(presses: list, now: dict) -> dict:
    """The best two numbers by hits - 2 x false pops, each press judged by those found without it; and the present ones' score."""
    sg = [(p["what"] == "push", signs(p["reads"])) for p in presses if p["what"] != "now"]   # (a push right as it lands has no climb to find: fit_now)
    cells = [(c, s) for c in CLIMBS for s in SHIFTS]
    worth = [[(1 if push else -2) if pops(g, *c) else 0 for c in cells] for push, g in sg]
    total = [sum(col) for col in zip(*worth)] or [0] * len(cells)

    def best(sums):                      # between equals the nearest to the present ones
        top = max(sums)
        return min((i for i, v in enumerate(sums) if v == top),
                   key=lambda i: abs(cells[i][0] - now["climb"]) / 10 + abs(cells[i][1] - now["shift"]) / 5)
    hits = false = 0
    for w, (push, _) in zip(worth, sg):
        if w[best([a - b for a, b in zip(total, w)])]:
            hits, false = hits + push, false + (not push)
    old = [(push, pops(g, now["climb"], now["shift"])) for push, g in sg]
    oh, of = sum(p and o for p, o in old), sum(o and not p for p, o in old)
    c, s = cells[best(total)]
    better = hits - 2 * false > oh - 2 * of and false <= of and 5 * hits >= 4 * oh   # (one that never pops is no rule)
    return {"climb": c, "shift": s, "hits": hits, "false": false, "old_hits": oh, "old_false": of,
            "pushes": sum(p for p, _ in sg), "others": sum(not p for p, _ in sg), "better": better and (c, s) != (now["climb"], now["shift"])}


def told(run: list, rule: dict) -> str:
    """A run in few words: how many popped, and how many had one of the two signs and never both at once."""
    held = [p for p in run if p["ms"] >= FROM_MS]
    sg = [signs(p["reads"]) for p in held]
    popped = [pops(g, rule["climb"], rule["shift"]) for g in sg]
    near = sum(not o and any(c >= rule["climb"] for c, _ in g) for o, g in zip(popped, sg))
    top = sorted(max((c for c, _ in g), default=0) / 10 for g in sg)
    n = {w: sum(p["what"] == w for p in run) for w in (*MARKED, *HOME, "free", "again", "unmarked")}
    return (", ".join(f"{v} {w}" for w, v in n.items() if v) + f"; {sum(popped)} of {len(held)} held ones pop, {near} climbed enough and didn't shift with it"
            + (f"; climbs {top[0]:.0f} to {top[-1]:.0f}%, middle {top[len(top) // 2]:.0f}%" if top else ""))


def ok(rule) -> bool:
    c, s, n = rule["climb"], rule["shift"], rule.get("now", 0)
    return all(type(v) is int for v in (c, s, n)) and 50 <= c <= 200 and 30 <= s <= 150 and (n == 0 or 1500 <= n <= 6000)


def state(folder: Path | None = None) -> dict:
    s = {"rule": dict(START), "before": None, "sent": True, "fitted": 0, "firm": False}   # firm: "now" was decided, not found: a fit never touches it
    try:
        k = json.loads(((folder or FOLDER) / "rule.json").read_text())
        if ok(k["rule"]) and (k.get("before") is None or ok(k["before"])):
            s.update({n: k[n] for n in s if n in k})
            s["rule"] = {"now": 0, **s["rule"]}
    except (OSError, ValueError, KeyError, TypeError):
        pass
    return s


def _keep(s: dict, folder: Path) -> None:
    folder.mkdir(parents=True, exist_ok=True)
    tmp = folder / "rule.json.part"
    tmp.write_text(json.dumps(s))
    tmp.replace(folder / "rule.json")


def _labels(folder: Path) -> dict:
    """What a press was when its line couldn't say: Teach asked for a push, nobody clicked, and up to 29 Dec 7:20 PM Puffs wrote
    "unmarked" (since then the step itself says what it was). {"1798600686": "push"}; the lines stay as they came."""
    try:
        return {int(k): v for k, v in json.loads((folder / "labels.json").read_text()).items() if v in MARKED}
    except (OSError, ValueError, AttributeError):
        return {}


def _lines(folder: Path) -> list:
    try:
        return (folder / "presses.txt").read_text().splitlines()
    except OSError:
        return []


def take(text: str, run_over: bool, log=print, folder: Path | None = None) -> dict | None:
    """What Puffs' card holds: the new presses are added to ours, and the rule fitted again if it's time. The fit, or None."""
    folder = folder or FOLDER
    with _lock:
        have = _lines(folder)
        seen = set(have)
        new = [ln for ln in dict.fromkeys(text.splitlines()) if ln not in seen and parse(ln)]
        if new:
            folder.mkdir(parents=True, exist_ok=True)
            with (folder / "presses.txt").open("a") as f:
                f.write("".join(ln + "\n" for ln in new))
        label = _labels(folder)

        def read(lines):
            return [{**p, "what": label.get(p["at"], p["what"])} if p["where"] == "teach" and p["what"] == "unmarked" else p for p in map(parse, lines) if p]
        marked = [p for p in read(have + new) if p["what"] in MARKED and p["where"] != "round"]
        s = state(folder)
        fresh = len(marked) - s["fitted"]
        ours = read(new)
        for where in ("teach", "practice", "home"):   # one line a run (29 Dec)
            run = [p for p in ours if p["where"] == where]
            if run:
                log(f"force: {where}, {len(run)} new presses: {told(run, s['rule'])}; {len(marked)} marked of {len(have) + len(new)} in all")
        if taught := [p["what"] for p in ours if p["where"] == "round"]:
            log(f"force: Teach, {len(taught)} new presses: " + ", ".join(f"{taught.count(k)} {k}" for k in (*ROUND, "again") if k in taught))
        if fresh < (1 if run_over else ENOUGH):
            return None
        r = fit(marked[-MOST:], s["rule"])
        free = [signs(p["reads"]) for p in map(parse, have + new) if p and p["what"] == "free"][-MOST:]
        r["free"] = len(free)              # nobody said what they were: only how many would pop, never a reason to change
        r["free_pop"], r["free_popped"] = (sum(pops(g, *x) for g in free) for x in ((r["climb"], r["shift"]), (s["rule"]["climb"], s["rule"]["shift"])))
        want = {k: r[k] if r["better"] else s["rule"][k] for k in ("climb", "shift")}
        r["landing"] = low = fit_now(marked[-MOST:], {**want, "now": s["rule"]["now"]})
        want["now"] = s["rule"]["now"] if s["firm"] else low["now"]   # (30 Dec: a hard press is a push, also one that's then held)
        was = s["rule"]
        s["fitted"] = len(marked)
        if want != was:
            s.update(before=was, rule=want, sent=False)
        _keep(s, folder)
        log(f"force: fitted to {r['pushes']} pushes and {r['others']} others: {r['climb'] / 10:g}% and {r['shift'] / 10:g} px, {r['hits']} hits, {r['false']} false; "
            f"now {was['climb'] / 10:g}% and {was['shift'] / 10:g} px, {r['old_hits']} hits, {r['old_false']} false; of {r['free']} unmarked {r['free_pop']} would pop, now {r['free_popped']}; {'changed' if r['better'] else 'kept'}")
        log(f"force: pushes right on landing: {low['hits']} more of the {low['asked']} the climb misses, {low['false']} false in all (the climb alone {low['had']}); "
            + (f"pops from {want['now']}" + (", as decided" if s["firm"] else "") if want["now"] else "off"))
        return r


def refit(log=print, folder: Path | None = None) -> dict | None:
    """The rule worked out again from what's kept (tools/puffs_force_rule.py fit), when the way it's done has changed."""
    folder = folder or FOLDER
    with _lock:
        s = state(folder)
        s["fitted"] = 0
        _keep(s, folder)
    return take("", True, log, folder)


def back(folder: Path | None = None) -> dict | None:
    """The rule before this one, again (tools/puffs_force_rule.py back)."""
    folder = folder or FOLDER
    with _lock:
        s = state(folder)
        if not s["before"]:
            return None
        s.update(rule=s["before"], before=s["rule"], sent=False)
        _keep(s, folder)
        return s["rule"]


def answer(body: str, folder: Path | None = None) -> bytes | None:
    """For Puffs' log post: the rule, if it hasn't said it took it."""
    folder = folder or FOLDER
    if "force rule: took" not in body and not (folder / "rule.json").exists():
        return None
    with _lock:
        s = state(folder)
        r = s["rule"]
        took = re.findall(r"force rule: took (\d+) (\d+)(?: (\d+))?", body)
        if took and not s["sent"] and tuple(int(v or 0) for v in took[-1]) == (r["climb"], r["shift"], r["now"]):
            s["sent"] = True
            _keep(s, folder)
        return None if s["sent"] else b"ok force %d %d %d" % (r["climb"], r["shift"], r["now"])


def news(body: str) -> tuple[bool, bool]:
    """(are there presses to fetch, did a Teach run end) in these lines of Puffs' log."""
    over = bool(re.search(r"force teach: (all done|left)", body))
    return over or "force try: over" in body, over


def take_maps(fetch, get, folder: Path | None = None) -> int:
    """The presses' whole maps, about 1 MB a file: those we lack, and our newest again, which may have grown. get(name, path) writes one."""
    folder = (folder or FOLDER) / "maps"
    now = fetch("maps.at").strip()
    if not re.fullmatch(r"\d{1,5}", now):
        return 0
    have = sorted(int(m[1]) for f in folder.glob("map-*.bin") if (m := re.fullmatch(r"map-(\d{5})\.bin", f.name)))
    got = 0
    for k in range(max(int(now) - 199, have[-1] if have else 0), int(now) + 1):
        folder.mkdir(parents=True, exist_ok=True)
        try:
            get(f"map-{k:05d}.bin", folder / f"map-{k:05d}.bin")
            got += 1
        except OSError as e:
            if getattr(e, "code", 0) != 404:   # begun but not written yet, or gone over there
                raise
    return got


def maps(path: Path):
    """The presses of one such file: {at, build, where, what, ms, pop, tx, rx, reads: [(ms, [tx * rx numbers])]}. Stops where it's cut."""
    b, i = path.read_bytes(), 0
    while (end := b.find(b"\n", i, i + 120)) > 0:
        w = b[i:end].decode("ascii", "replace").split()
        if len(w) != 11 or w[0] != "m1":
            return
        n, tx, rx, big = map(int, w[7:11])
        size, i = 2 + 2 * tx * rx, end + 1
        if i + n * size > len(b):
            return
        reads = []
        for k in range(n):
            r = b[i + k * size:i + (k + 1) * size]
            reads.append((int.from_bytes(r[:2], "little"), list(struct.unpack((">" if big else "<") + f"{tx * rx}h", r[2:]))))
        i += n * size
        yield {"at": int(w[1]), "build": w[2], "where": w[3], "what": w[4], "ms": int(w[5]), "pop": int(w[6]), "tx": tx, "rx": rx, "reads": reads}


def watch(fetch, log, get=None):
    """The bridge's: call the result with each log post. fetch(name) gives a file of Puffs' card as text, "" for none."""
    def go(over):
        try:
            text = fetch("train.old") + fetch("train.log")
            take(text, over, log)
            if get and (n := take_maps(fetch, get)):
                log(f"force: whole maps, {n} files taken over")
        except Exception as e:           # Puffs is away: the next run, or the next start, fetches them all
            log(f"force: the presses couldn't be fetched ({type(e).__name__})")

    def seen(body: str):
        have, over = news(body)
        if have:
            threading.Thread(target=go, args=(over,), daemon=True, name="force-fit").start()
    return seen
