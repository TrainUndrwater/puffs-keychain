"""A model of PSRAM's TLSF heap (ESP-IDF heap: good-fit, 32 second-level classes, the head of the first
non-empty class at or above the rounded request, split, coalesced on free), replaying two sequences from the logs,
the old way and the bigbuf way, and printing PSRAM largest after each. A model: it shows the mechanism and how big the
difference is, not Puffs's exact numbers (those come after the 27th, on Puffs)."""
import sys

SL_LOG2 = 5
KB = 1024
FRAME = 466 * 466 * 2 + 16


class Heap:
    def __init__(self, size):
        self.blocks = [[0, size, False, 0]]   # [addr, size, used], by address

    def _cls(self, n, up):
        fl = max(n.bit_length() - 1, SL_LOG2)
        if up:
            n = n + (1 << (fl - SL_LOG2)) - 1
            fl = max(n.bit_length() - 1, SL_LOG2)
        sl = (n >> (fl - SL_LOG2)) - (1 << SL_LOG2)
        return fl, sl

    def alloc(self, n):
        n = (n + 15) & ~15
        want = self._cls(n, True)   # every block in this class or above holds n
        best = None
        for b in self.blocks:
            if b[2]:
                continue
            c = self._cls(b[1], False)
            if c < want:
                continue
            key = (c, -b[3])   # the lowest class; in it, the list's head (the last one freed)
            if best is None or key < best[0]:
                best = (key, b)
        if not best:
            return None
        b = best[1]
        i = self.blocks.index(b)
        if b[1] - n >= 64:
            self.blocks.insert(i + 1, [b[0] + n, b[1] - n, False, b[3]])
            b[1] = n
        b[2] = True
        return b[0]

    _stamp = 0

    def free(self, addr):
        Heap._stamp += 1
        i = next(k for k, b in enumerate(self.blocks) if b[0] == addr and b[2])
        b = self.blocks[i]
        b[2], b[3] = False, Heap._stamp
        if i + 1 < len(self.blocks) and not self.blocks[i + 1][2]:
            b[1] += self.blocks.pop(i + 1)[1]
        if i > 0 and not self.blocks[i - 1][2]:
            self.blocks[i - 1][1] += self.blocks.pop(i)[1]
            self.blocks[i - 1][3] = Heap._stamp

    def largest(self):
        return max([b[1] for b in self.blocks if not b[2]] or [0])


class Pool:   # bigbuf_logic.c, in Python: blocks handed on as they are
    def __init__(self, heap):
        self.h, self.e = heap, {}   # addr -> [cap, pooled]

    def get(self, n):
        if n < 256 * KB or n > FRAME:
            return self.h.alloc(n)
        fit = [a for a, (c, p) in self.e.items() if p and c >= n and c - n <= 64 * KB]
        if fit:
            self.e[fit[0]][1] = False
            return fit[0]
        for a in [a for a, (c, p) in self.e.items() if p]:
            self.h.free(a); del self.e[a]
        cap = FRAME if FRAME - n <= 64 * KB else n
        a = self.h.alloc(cap)
        if a is not None:
            self.e[a] = [cap, False]
        return a

    def put(self, a):
        if a in self.e:
            self.e[a][1] = True
        else:
            self.h.free(a)

    def trim(self):
        for a in [a for a, (c, p) in self.e.items() if p]:
            self.h.free(a); del self.e[a]

    def largest(self):
        return max([self.h.largest()] + [c for c, p in self.e.values() if p])


def boot(h, pool):
    """After boot, as logged: the face's pair and the Alerts picture held, other things around them, one big free run."""
    held = [h.alloc(600 * KB)]                       # LVGL, fonts, Wi-Fi, the rest (one lump)
    face = [pool.get(FRAME), pool.get(FRAME)]
    held.append(h.alloc(40 * KB))
    pic = pool.get(466 * 466 * 2)
    held.append(h.alloc(96 * KB))                    # something allocated after the picture (it sits after it)
    return held, face, pic


def midnight(new):
    h = Heap(3200 * KB)   # the part of PSRAM these live in (the rest holds the long-lived things)
    pool = Pool(h)
    held, face, pic = boot(h, pool)
    labels = [h.alloc(22 * KB) for _ in range(6)]   # the baked words (133 KB)
    small = []
    # the free space as logged before midnight: a big run, nothing small free
    before = h.largest()
    # 00:00: the age labels change; the made-ahead Alerts is dropped and made again
    if not new:
        for a in labels: h.free(a)
        pool.e.pop(pic); h.free(pic)                     # the old code frees it outright
        small = [h.alloc(n) for n in [2048, 768, 512, 4096, 1536] * 3]  # list_open's objects and texts (~27 KB)
        pic = h.alloc(466 * 466 * 2)
        labels = [h.alloc(22 * KB) for _ in range(6)]   # baked again, 0 kept
    else:
        pool.put(pic)                                    # warm_drop_ex(redo): to the pool, the words kept
        pic = pool.get(466 * 466 * 2)                    # warm_fill: the picture's block first: the same one
        small = [h.alloc(n) for n in [2048, 768, 512, 4096, 1536] * 3]
        new_age = [h.alloc(4 * KB) for _ in range(6)]    # only the age labels baked again
    return before, h.largest()


def camera(new, face_px=466 * 466 * 2):
    h = Heap(3200 * KB)
    pool = Pool(h)
    held, face, pic = boot(h, pool)
    before = h.largest()
    # the player opens: Alerts' picture let go, the clip's first buffer taken for the slide (face still held)
    if new: pool.put(pic)
    else: pool.e.pop(pic); h.free(pic)
    jpg = h.alloc(128 * KB)                         # the still's JPEG
    a = pool.get(464 * 464 * 2 + 16) if new else h.alloc(464 * 464 * 2 + 16)
    h.free(jpg)
    # it lands: the face's pair let go, the clip's second buffer taken; the decoder's block
    for f in face:
        pool.put(f) if new else (pool.e.pop(f), h.free(f))
    b = pool.get(464 * 464 * 2 + 16) if new else h.alloc(464 * 464 * 2 + 16)
    blk = h.alloc(22 * KB)
    cjpg = h.alloc(64 * KB)                         # a frame's JPEG from the card
    mid = [h.alloc(3 * KB) for _ in range(8)]       # the player's labels and timers
    # it closes: the clip's buffers go, the face's pair comes back
    for x in (a, b):
        pool.put(x) if new else h.free(x)
    face = [pool.get(face_px) if new else h.alloc(face_px) for _ in range(2)]
    h.free(cjpg)
    pool.trim()
    ok = all(f is not None for f in face)
    return before, h.largest(), ok


if __name__ == "__main__":
    for name, fn in [("midnight Alerts redo", midnight), ("camera clip, 466 px face", camera)]:
        for new in (False, True):
            r = fn(new)
            print("%-26s %-6s PSRAM largest before %4d KB, after %4d KB%s" % (
                name, "bigbuf" if new else "old", r[0] // KB, r[1] // KB,
                "" if len(r) < 3 else ("" if r[2] else "  (face pair did NOT come back)")))


def cycles(mode, n=10, face_px=466 * 320 * 2, slack=64 * KB):
    """mode: old / bigbuf. Face -> clip -> face, n times, with a midnight Alerts remake after the 5th and a drawing
    (its 191 KB JPEG read, a 464 px picture, freed) after the 8th. PSRAM largest after each round."""
    global FRAME
    h = Heap(3200 * KB)
    pool = Pool(h)
    pool_slack = slack
    new = mode == "bigbuf"

    def get(n):
        if not new:
            return h.alloc(n)
        fit = [a for a, (c, p) in pool.e.items() if p and c >= n and c - n <= pool_slack]
        if fit:
            pool.e[fit[0]][1] = False
            return fit[0]
        if n < 256 * KB or n > FRAME:
            return h.alloc(n)
        for a in [a for a, (c, p) in pool.e.items() if p]:
            h.free(a); del pool.e[a]
        cap = FRAME if FRAME - n <= 64 * KB else n   # fresh blocks round up only within 64 KB
        a = h.alloc(cap)
        if a is not None:
            pool.e[a] = [cap, False]
        return a

    def put(a):
        if new and a in pool.e: pool.e[a][1] = True
        else:
            pool.e.pop(a, None); h.free(a)

    held = [h.alloc(600 * KB)]
    face = [get(face_px), get(face_px)]
    held.append(h.alloc(40 * KB))
    pic = get(466 * 466 * 2)
    held.append(h.alloc(96 * KB))
    labels = [h.alloc(22 * KB) for _ in range(6)]
    out = []
    for r in range(n):
        put(pic)                                    # the camera player opens: Alerts' picture let go
        jpg = h.alloc(128 * KB)
        a = get(464 * 464 * 2 + 16)
        h.free(jpg)
        for f in face: put(f)
        b = get(464 * 464 * 2 + 16)
        blk, cj = h.alloc(22 * KB), h.alloc(64 * KB)
        mid = [h.alloc(3 * KB) for _ in range(8)]
        put(a); put(b)
        face = [get(face_px), get(face_px)]
        h.free(cj); h.free(blk)
        for m in mid: h.free(m)
        if new: [put(x) for x in []]
        pic = get(466 * 466 * 2)                    # back on home: Alerts made ahead again
        if new:
            for x in [x for x, (c, p) in pool.e.items() if p]: h.free(x); del pool.e[x]   # the 3 s trim
        if r == 4:                                  # midnight remake
            if new:
                put(pic); pic = get(466 * 466 * 2)
                [h.alloc(n) for n in [2048, 768, 512, 4096, 1536] * 3]
            else:
                for l in labels: h.free(l)
                put(pic)
                [h.alloc(n) for n in [2048, 768, 512, 4096, 1536] * 3]
                pic = h.alloc(466 * 466 * 2)
                labels = [h.alloc(22 * KB) for _ in range(6)]
        if r == 7:                                  # a drawing opened and closed (watch_warm_free first)
            put(pic)                                # the drawing's picture takes the Alerts block (bigbuf)
            d = get(464 * 464 * 2 + 16); j = h.alloc(191 * KB); h.free(j)
            put(d)
            pic = get(466 * 466 * 2)
            if new:
                for x in [x for x, (c, p) in pool.e.items() if p]: h.free(x); del pool.e[x]
        out.append(h.largest() // KB)
    return out


if __name__ == "__main__" and "--christmas" in sys.argv:
    for label, mode, slack in [("old", "old", 64 * KB), ("bigbuf, own size", "bigbuf", 64 * KB),
                               ("bigbuf, lends to the face", "bigbuf", 160 * KB)]:
        print("%-26s %s" % (label, " ".join("%4d" % x for x in cycles(mode, slack=slack))))
