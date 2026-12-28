#!/usr/bin/env python3
"""Where a face's loop starts moving (27 Dec 9:16: Juniper picked in Faces showed her first frame in 344 ms, but her
loop opens with ~0.5 s of near-still frames, so she seemed to take ages to start). The keychain starts a picked face
at the profile line's start=N (sprites.c), so the first frames shown already move.

    python3 tools/face_start.py ~/Puffs/sd-staging-juniper-v5/puffs/sprites/juniper/idle.bin   # prints start=N

N is the first frame from which the next RUN steps all move: a step's score is the mean absolute difference of two
frames' brightness (0-255) over the lit area (pixels lit in either frame, the keychain's vc_lit565 rule), and it
moves when that is over THRESHOLD. Frames are
read from the converted idle.bin (PSPR v1 raw, v2 row-packed or v3 indexed, tools/sprites_to_sd.py), so N counts the frames the
keychain plays (the converter trims dark ends). tools/puffs_add_face.py adds it to the profile line it prints."""
import struct
import sys
from pathlib import Path

# Brightness steps over the lit area (measured 27 Dec on juniper-v5, ollie-v3, finn-v4, pip): a held pose with only a
# breath or a twinkle scores 0.3-1.2 (juniper's frames 0-3, finn's hold at 8-10); a turn or a wave eases in through
# 2-3 and runs at 5-30. 2.0 sits just over the still noise, so the start lands where the ease-in begins.
THRESHOLD = 2.0
RUN = 3        # three steps in a row (0.2 s at 15 fps): one flicker doesn't count, nor a lone step before a lull
LATEST = 0.5   # never later than half the loop: a face that never passes the threshold starts at 0


def frames(path: Path):
    """(w, h, count, loop_ms) and a generator of frames as h x w uint16 RGB565 arrays."""
    import numpy as np
    data = Path(path).read_bytes()
    if data[:4] != b"PSPR":
        raise ValueError(f"{path}: not a PSPR file")
    ver, fmt, w, h, n, loop_ms = struct.unpack_from("<BBHHHH", data, 4)
    pals, band_rows, o0 = None, 0, 14
    if ver == 3 and fmt == 1:   # 27 Dec: 8-bit indexed (sprites_to_sd.py --pal8): per band of rows a palette
        band_rows, bands = struct.unpack_from("<HB", data, 14)
        o0, pals = 17, []
        for _ in range(bands):
            k = struct.unpack_from("<H", data, o0)[0]
            pals.append(np.zeros(256, np.uint16))
            pals[-1][:k] = np.frombuffer(data, "<u2", k, o0 + 2)
            o0 += 2 + 2 * k
    elif fmt != 0 or ver not in (1, 2):
        raise ValueError(f"{path}: version {ver} format {fmt}: not RGB565 v1/v2 or indexed v3")

    def gen():
        o = o0
        for _ in range(n):
            if ver == 1:
                fr = np.frombuffer(data, "<u2", w * h, o).reshape(h, w)
                o += w * h * 2
            else:
                size = struct.unpack_from("<I", data, o)[0]
                o += 4
                end, p = o + size, o
                fr = np.zeros((h, w), np.uint16)
                for y in range(h):
                    x0, cnt = struct.unpack_from("<HH", data, p)
                    p += 4
                    if cnt and pals is not None:
                        fr[y, x0:x0 + cnt] = pals[y // band_rows][np.frombuffer(data, np.uint8, cnt, p)]
                        p += cnt
                    elif cnt:
                        fr[y, x0:x0 + cnt] = np.frombuffer(data, "<u2", cnt, p)
                        p += cnt * 2
                o = end
            yield fr
    return (w, h, n, loop_ms), gen()


def _luma_lit(fr):
    import numpy as np
    r, g, b = (fr >> 11) & 31, (fr >> 5) & 63, fr & 31
    lit = (r > 3) | (g > 7) | (b > 3)   # vc_lit565 (voicechat_logic.h)
    y = (r.astype(np.float32) * (255 / 31) * 0.299 + g * (255 / 63) * 0.587 + b * (255 / 31) * 0.114)
    return y, lit


def step_scores(frame_iter) -> list[float]:
    """Mean |brightness change| over the lit area from each frame to the next."""
    out, prev = [], None
    for fr in frame_iter:
        y, lit = _luma_lit(fr)
        if prev is not None:
            py, plit = prev
            m = lit | plit
            out.append(float(abs(y[m] - py[m]).mean()) if m.any() else 0.0)
        prev = (y, lit)
    return out


def start_frame(scores: list[float], threshold: float = THRESHOLD, latest: float = LATEST, run: int = RUN) -> int:
    """The first frame whose next `run` steps are all over the threshold (0: it moves from the start, or doesn't
    within the first half of the loop)."""
    n = len(scores) + 1
    for i in range(len(scores) - run + 1):
        if i > n * latest:
            break
        if all(s > threshold for s in scores[i:i + run]):
            return i
    return 0


def start_of(path: Path, threshold: float = THRESHOLD) -> int:
    return start_frame(step_scores(frames(path)[1]), threshold)


def main(argv=None) -> int:
    argv = sys.argv[1:] if argv is None else argv
    if not argv:
        print(__doc__)
        return 2
    for p in argv:
        (w, h, n, loop_ms), it = frames(Path(p).expanduser())
        sc = step_scores(it)
        s = start_frame(sc)
        head = " ".join(f"{x:.1f}" for x in sc[:max(s + 3, 12)])
        print(f"{p}: {n} frames, {loop_ms} ms loop: start={s} ({s * loop_ms // max(n, 1)} ms in); steps {head} ...")
    return 0


if __name__ == "__main__":
    sys.exit(main())
