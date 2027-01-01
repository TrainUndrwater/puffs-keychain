#!/usr/bin/env python3
"""The "hr" lines of battery.log (firmware/main/heap_rec.h) as a list a replay can take, one talk or all of them.

  heap_rec_read.py battery.log            what each talk holds
  heap_rec_read.py battery.log 3          the third one's list, tab-separated: ms, what, address (hex, from the heap's base), bytes
                                          hole / endhole: the free pieces of 4 KB and more at its start and its end
                                          alloc, free: pieces of 2 KB and more; one freed without an alloc stood before the talk
                                          small: ms (the window's start), region's address, net bytes, takes, frees, window ms
                                          start, end, last: marks. lost: from here pieces are missing (no room for them)
Where the owners' lines ("hr o", "hr n": the pieces in the two worst places, with who asked for them) name an address, xtensa-esp32s3-elf-addr2line -e with the flashed ELF names it."""
import re
import sys

D = {c: i for i, c in enumerate("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_")}
LINE = re.compile(r"\bhr (1 heap|2 big|[bson]\d+)\b ?(.*)$")
MARK = {1: "start", 2: "end", 3: "last"}


def number(s):
    v = 0
    for c in s:
        v = v << 6 | D[c]
    return v


def records(s):
    return [number(s[i:i + 11]) for i in range(0, len(s) // 11 * 11, 11)]


def talks(lines):
    """Each: head (numbers), big (raw), small (raw), stand (text), missing (line names that never came)."""
    out = []
    for raw in lines:
        m = LINE.search(raw.rstrip("\n"))
        if not m:
            continue
        kind, rest = m.groups()
        if kind == "1 heap":
            h = re.match(r"(\w+) to (\w+), base (\w+), own (\w+)\+(\d+), (\d+) ms, talk over at (\d+), (\d+) lines", rest)
            if not h:
                continue
            g = h.groups()
            out.append({"lo": int(g[0], 16), "hi": int(g[1], 16), "base": int(g[2], 16), "own": int(g[3], 16), "own_size": int(g[4]),
                        "ms": int(g[5]), "over": int(g[6]), "lines": int(g[7]), "b": {}, "s": {}, "stand": [], "near": [], "step": 1,
                        "n": 0, "sn": 0, "lost": (0, 0, 0), "lost_small": 0})
        elif not out:
            continue
        elif kind == "2 big":
            h = re.match(r"(\d+), again \d+, lost (\d+) takes (\d+) frees from (\d+) ms; small (\d+) of (\d+)00 ms, lost (\d+)", rest)
            if h:
                g = [int(x) for x in h.groups()]
                out[-1].update(n=g[0], lost=tuple(g[1:4]), sn=g[4], step=g[5], lost_small=g[6])
        elif kind[0] == "o":
            out[-1]["stand"].append(rest)
        elif kind[0] == "n":
            out[-1]["near"].append(rest)
        else:
            out[-1][kind[0]][int(kind[1:])] = rest.split(" ")[0]
    for t in out:
        want = [("b", i) for i in range((t["n"] + 13) // 14)] + [("s", i) for i in range((t["sn"] + 13) // 14)]
        t["missing"] = ["%s%d" % w for w in want if w[1] not in t[w[0]]]
    return out


def replay(t):
    """(ms, what, address from base, bytes, ...) in order."""
    big, started, last = [], False, False
    lost_at = t["lost"][2] if t["lost"][0] or t["lost"][1] else None
    for i in sorted(t["b"]):
        for v in records(t["b"][i]):
            ms, at, size, op = v >> 44, (v >> 23 & 0x1FFFFF) * 4, (v >> 2 & 0x1FFFFF) * 4, v & 3
            if op == 3:
                what = MARK.get(at // 4, "?")
                started, last = started or what == "start", last or what == "last"
                big.append((ms, what, 0, 0))
            elif op == 2:
                n = at // 4
                a, f = big[-2], big[-1]                          # its take and free, n times more until ms
                t0 = f[0]
                for k in range(1, n + 1):
                    when = t0 + (ms - t0) * k // n
                    big += [(when, "alloc") + a[2:], (when, "free") + f[2:]]
            elif op == 1 and (last or not started):
                big.append((ms, "endhole" if last else "hole", at, size))
            else:
                big.append((ms, "free" if op == 1 else "alloc", at, size))
    small = []
    for i in sorted(t["s"]):
        for v in records(t["s"][i]):
            net = v & 0x7FFFF
            net = (net - (1 << 19) if net >> 18 else net) * 4
            small.append(((v >> 50) * 100, "small", (v >> 43 & 127) << 16, net, v >> 31 & 0xFFF, v >> 19 & 0xFFF, t["step"] * 100))
    if lost_at is not None:
        k = next((i for i, e in enumerate(big) if e[1] not in ("hole", "start") and e[0] >= lost_at), len(big))
        big.insert(k, (lost_at, "lost", 0, 0) + t["lost"][:2])
    # stable: the big ones keep their order, a window's sum goes before what came in it; the holes stay first and last
    head = [e for e in big if e[1] == "hole"]
    tail = [e for e in big if e[1] in ("last", "endhole")]
    mid = [e for e in big if e[1] not in ("hole", "last", "endhole")]
    return head + sorted(small + mid, key=lambda e: e[0]) + tail


def main(argv):
    if len(argv) not in (2, 3):
        print(__doc__)
        return 2
    with open(argv[1], errors="replace") as f:
        all_ = talks(f)
    if len(argv) == 3:
        for e in replay(all_[int(argv[2]) - 1]):
            print("\t".join(["%d" % e[0], e[1], "%x" % e[2]] + [str(x) for x in e[3:]]))
        return 0
    for i, t in enumerate(all_, 1):
        print("%d: %d ms, over at %d; %d big, %d small sums of %d ms; lost %d takes, %d frees%s, %d small%s" % (
            i, t["ms"], t["over"], t["n"], t["sn"], t["step"] * 100, t["lost"][0], t["lost"][1],
            " from %d ms" % t["lost"][2] if t["lost"][0] or t["lost"][1] else "", t["lost_small"],
            "; LINES MISSING: " + " ".join(t["missing"]) if t["missing"] else ""))
        for s in t["stand"]:
            print("   standing between big free pieces (bytes*count/task/kind):", s)
        for s in t["near"]:
            print("   keeps", s)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
