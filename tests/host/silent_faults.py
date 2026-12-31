"""The silent speaker test with nobody stepping in, under random faults: slow and lost answers, music that starts up to
30 s after the order, a leader that says nothing while it loads (up to 70 s; what it is told then may be done afterwards), Wi-Fi gone, a speaker gone, rooms that join late or refuse, power cuts (Puffs back after 15-150 s,
or never: the Mac puts it back). Two rules: never heard, and every room as it was. Made-up rooms only, no network.

  python -W ignore tests/host/silent_faults.py <cinema|elsewhere|without|with> <base> [seconds]     random runs, seeds base*100000+n
  python -W ignore tests/host/silent_faults.py <cinema|without|with> seeds 4300413 ...    these seeds, each with its timeline
(without / with: upstairs without and with the room that is asked about first; the Den stands for it.)
Some seeds need the runs before them (the C code keeps what it learned): then run the same base again."""
import collections
import os
import pathlib
import random
import signal
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import test_silent as T  # noqa: E402

S, W = T.S, T.W
CASE = next(c for c in vars(T).values() if isinstance(c, type) and issubclass(c, T.unittest.TestCase) and hasattr(c, "never_heard"))
WHERE = {"cinema": T.CINEMA, "elsewhere": T.CINEMA, "without": dict(names="Attic|Bunk Room|Loft|Pantry", rooms="upstairs", said="play it upstairs"), "with": {}}
SHOWN = ("Stop", "Pause", "SetMute")


HANGS = 180                                         # real seconds, only to find a run that never ends: one takes less than 1, on a busy Mac longer


def late(*a): raise TimeoutError(f"hung: over {HANGS} s of real time")


_cloud = S.Home.cloud


def cloud(self, kind, group):                       # an order, and when its music will come
    n, v = len(self.todo2), _cloud(self, kind, group)
    if len(self.todo2) > n:
        x = self.todo2[-1]
        self.calls.append((self.now(), x[2], "ORDER (its music comes at %d, %s)" % (x[0], x[3])))
    return v


S.Home.cloud = cloud


def faults(r, f, seed):
    def change(h):
        o = random.Random("opening %d" % seed)      # (its own: the rest of a seed stays as it was)
        if o.random() < .4: f["opening"] = h.opening = o.choice([0, 100, 700]), o.choice([0, 400, 3000])
        if o.random() < .4: h.loads = f["loads"] = tuple(o.choice([1500, 3000, 6000, 12000, 18000, 25000, 40000, 70000]) for _ in range(2)); h.takes = f["takes"] = o.choice([0., .5, 1.])
        if r.random() < .4: f["slow net"] = 1; h.late = lambda room, a: int(h.r.lognormvariate(5.4, .8))
        if r.random() < .4: f["lost"] = 1; h.lose = lambda room, a: h.r.random() < .06
        if r.random() < .7: f["slow start"] = h.slow_start = r.randint(2000, 30000)
        if r.random() < .1: h.stopped = .5; f["stands"] = 1
        if r.random() < .3: a = r.randint(1000, 40000); f["wifi"] = h.down = [(a, a + r.choice([4000, 20000, 90000, 200000]))]
        if r.random() < .2:
            a = r.randint(1000, 40000)
            x = r.choice(["Attic", "Loft", "Pantry", "Den"])
            f["gone"] = (x, a, a + r.choice([5000, 30000, 200000]))
            h.gone[x] = f["gone"][1:]
        if r.random() < .3:
            for x in h.want: h.join_ms[x], h.join_no[x] = r.choice([0, 1000, 3000, 8000]), r.choice([0, 0, 1])
            f["joins"] = 1
    return change


def one(t, mode, seed, tally, bad, show):
    r, f = random.Random(seed), {}
    fault = faults(r, f, seed)
    only = dict(only=1) if mode == "elsewhere" else {}
    h = t.home((lambda h: (CASE.ELSEWHERE(h), fault(h))) if only else fault, seed=seed, lead=r.choice(list(W.PLACES.values())), **WHERE[mode])
    cut = r.random() < .4
    if cut:
        f["cut"] = r.randint(1500, 45000)
        try: t.cut(h, f["cut"], **only)
        except AssertionError: cut = False         # it was over before that
    else:
        h.begin(t.sos, h.msg(probe=r.randint(0, 1), **only))
    if cut and r.random() < .5:
        f["back"] = r.choice([15, 60, 118, 125, 150])
        h.t_off += f["back"] * 1000
        h.limit = h.t_off + 1500000
        h.begin(t.sos)
    elif cut:
        f["back"] = "mac"
        h.alone_for(1500)
        h.limit = h.t_off + 900000
        h.begin(t.sos)
    tally["cut" if cut else "whole"] += 1
    p = pathlib.Path("sonostest.log")
    tally["proven"] += p.exists() and '"ok":true' in p.read_text()
    ms = sum(b - a for a, b, _ in h.audible)
    if ms: tally["HEARD"] += 1; bad.append(("heard", seed, "%d ms" % ms, f))
    try: t.others_went_on(h)
    except AssertionError as e: tally["OTHERS TOUCHED"] += 1; bad.append(("others", seed, str(e)[:300], f))
    if h.late_out: tally["SENT AFTER THE STOP"] += 1; bad.append(("after the stop", seed, h.late_out[:3], f))
    if h.mute != t.before["mute"]:
        tally["STILL MUTED"] += 1
        bad.append(("muted", seed, [x for x in S.ROOMS if h.mute[x] != t.before["mute"][x]], f))
    elif not ms and h.muted_ever:
        try: t.as_it_was(h)
        except AssertionError as e:
            tally["NOT AS IT WAS"] += 1; bad.append(("not back", seed, str(e)[:300], f))
            if "groups and queues as they were" in h.logs.rsplit("put back in", 1)[-1]: tally["AND SAID IT WAS"] += 1; bad.append(("said wrong", seed, f))
    if show:
        span = {}
        for a, b, rooms in h.audible: span.setdefault(tuple(rooms), []).append((a, b))
        print("SEED", seed, f, "\n  heard:", {k: (v[0][0], v[-1][1]) for k, v in span.items()} or "never")
        print("  " + "; ".join("%d %s %s" % x[:3] for x in h.calls if x[2] in SHOWN or x[2].startswith("ORDER")))
        print("  Puffs: " + "\n         ".join(x for x in h.logs.split("\n") if x and "{" not in x))
        print("  Mac:  ", "\n         ".join(x for x in h.maclog if "{" not in x) or "nothing")


def main():
    mode, seeds = sys.argv[1], list(map(int, sys.argv[3:])) if sys.argv[2] == "seeds" else None
    base, end = 0 if seeds else int(sys.argv[2]), time.time() + (int(sys.argv[3]) if not seeds and len(sys.argv) > 3 else 45)
    CASE.setUpClass()
    signal.signal(signal.SIGALRM, late)
    t, n, tally, bad = CASE("test_the_cinema"), 0, collections.Counter(), []
    while n < len(seeds) if seeds else time.time() < end:
        seed = seeds[n] if seeds else base * 100000 + n
        n += 1
        t.setUp()
        signal.alarm(HANGS)
        try: one(t, mode, seed, tally, bad, bool(seeds))
        except Exception as e: tally["error " + type(e).__name__] += 1; bad.append(("error", seed, str(e)[-160:]))
        finally: signal.alarm(0); t.tearDown()
    print(mode, sys.argv[2], "runs", n, dict(tally))
    for b in sorted(bad, key=lambda b: b[0] != "heard"): print("  ", str(b)[:420])
    sys.stdout.flush()
    os._exit(1 if bad else 0)                       # (the C code's own threads don't end)


if __name__ == "__main__":
    main()
