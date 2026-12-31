#!/usr/bin/env python3
"""How often, and how soon, music asked for starts, on made-up speakers (tests/host/start_world.py): the firmware of one commit
against the one here. Nothing is sent to any speaker.
    tools/start_compare.py [commit] [homes per kind]"""
import concurrent.futures as cf
import pathlib
import statistics
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests/host"))
import start_world as W  # noqa: E402


def one(job):
    so, kind, seed, renumber = job
    w = W.world(kind, seed)
    if renumber is not None:
        w.renumber = renumber
    w.run(pathlib.Path(so))
    return kind, seed, w.plays_at, w.all_at, w.den_at, w.orders, w.end, w.late_rooms()


def table(name, rows):
    print(f"\n{name}\n{'':38}starts   middle    worst   all rooms in, middle   ask-first room sounded")
    for kind in [*W.KINDS, "all"]:
        r = [x for x in rows if kind in (x[0], "all")]
        at = sorted(x[2] for x in r if x[2] is not None)
        full = sorted(x[3] for x in r if x[3] is not None)
        s = lambda v: f"{v / 1000:.1f} s"  # noqa: E731
        print(f"{kind:38}{100 * len(at) / len(r):5.1f}% {s(statistics.median(at)) if at else '-':>8} {s(at[-1]) if at else '-':>8} "
              f"{100 * len(full) / len(r):8.1f}% {s(statistics.median(full)) if full else '-':>8} {sum(x[4] is not None for x in r):12}")


def main():
    commit, n = (sys.argv[1:] + ["90489bf7", "150"][len(sys.argv) - 1:])[:2]
    with tempfile.TemporaryDirectory() as d, cf.ProcessPoolExecutor(8) as ex:
        d = pathlib.Path(d)
        old = subprocess.run(["git", "-C", str(ROOT), "archive", commit, "firmware/main"], check=True, capture_output=True).stdout
        subprocess.run(["tar", "-x", "-C", str(d)], input=old, check=True)
        for name, fw in ((f"as it was ({commit})", d / "firmware/main"), ("as it is here", ROOT / "firmware/main")):
            so = W.build(fw, d / name.split()[-1].strip("()"))
            rows = list(ex.map(one, [(str(so), k, s, None) for k in W.KINDS for s in range(int(n))], chunksize=10))
            table(name, rows)
            print("not started:", [(r[0], r[1], r[6]) for r in rows if r[2] is None][:12] if name.endswith("here") else "")
            print("ask-first room sounded:", [(r[0], r[1]) for r in rows if r[4] is not None][:12])


if __name__ == "__main__":
    main()
