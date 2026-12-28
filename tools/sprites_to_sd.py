#!/usr/bin/env python3
"""
Turn a sprite sheet from the avatar page into files the keychain plays.

    pip3 install pillow
    python3 tools/sprites_to_sd.py ~/Downloads/tansy-sprites.png  /Volumes/PUFFS
    python3 tools/sprites_to_sd.py ~/Downloads/flurry-sprites.png /Volumes/PUFFS

Export the sheet (the avatar page's "Render sheet", or a Blender render). It
has one row per state. The six-row contract (owner, 9 Dec) is, in order:
idle, listening, thinking (the laptop "One sec" pose), talking (while a reply
is spoken), sleep, wake (a one-shot wake-up). Older 12-row sheets (idle,
listening, thinking, saved, working, weather, notes, confirm, sleep, dizzy,
fall, wake) still convert with --legacy; the keychain plays their working row
as thinking and idle as talking. A four-row reduced sheet (idle, listening,
talking, wake) also converts: thinking becomes a copy of listening and sleep a
dimmed idle, so the keychain needs nothing new. The row count is worked out from the sheet. Each row is one 2.6 second loop. 320 px frames with 48 frames each
play smoothly (about 16 fps from the card); 12 frames each looks choppy.

If <name>-sleep8.png sits next to the sheet (an 8-color dithered sleep loop
for the screen's low-power mode), it becomes sleep8.bin too.

This writes puffs/sprites/<name>/<state>.bin on the microSD card (the second
argument is the card, or any folder). Then pick the character in the device's
Faces picker (or CONFIG_PUFFS_SPRITE_SET, empty by default: Ollie, else the first
face on the card). With no face on the card, the simple drawn critter shows.

File format (little-endian): "PSPR", version u8, format u8 (0 = RGB565),
width u16, height u16, frames u16, loop_ms u16, then the frames.
  version 1: each frame is width x height RGB565 pixels, row by row.
  version 2 (--packed, the default): each frame is u32 byte count, then per
    row u16 first x, u16 count and that many RGB565 pixels. The black at both
    ends of every row is left out (it's pixels off on the AMOLED), so frames
    are about 40% of the size and read from the card that much faster.
  After the frames (27 Dec), a box table: per frame u16 x0, y0, x1, y1 (x1 and y1
    exclusive; all 0: nothing changed) bounding the pixels that differ from the
    frame before (frame 0's from the last), then "PBOX", u16 frames, u16 0. The
    keychain redraws just that box without comparing the two frames itself.
    The header stays version 2 (older firmware plays these files and ignores
    the table); a file without the table plays as before.
  version 3 (--pal8, 27 Dec; format 1 = indexed): after the header, u16 band
    rows, u8 bands, then per band u16 n and n RGB565 colours (index 0 black).
    Each band of rows has its own palette, shared by every frame of the file.
    Frames are version 2's rows with a u8 palette index per pixel: about half
    the card bytes. The box table follows as in version 2. Needs firmware
    that reads version 3 (27 Dec on); preview.bin stays version 1.

--shift-up N moves the picture up N pixels inside the frame (466 px sheets:
12 puts the fox's ears about 15 px from the top and its base about 10 px
from the bottom of the round screen).

--rotate 90|270 turns every frame clockwise by that much (after --shift-up).
Only for firmware that turns the rest of the picture in software. The
default firmware turns the screen in the controller (CONFIG_PUFFS_ROTATION),
which turns the sprites too: there, leave sprites unrotated.
"""
from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path

STATES = ["idle", "listening", "thinking", "talking", "sleep", "wake"]
# The reduced set (owner, 9 Dec): four rows, no thinking and no sleep. The
# converter fills those in so the keychain needs nothing new: thinking plays
# the listening row, sleep plays a dimmed idle.
REDUCED_STATES = ["idle", "listening", "talking", "wake"]
FRAME_SIZES = (288, 320, 380, 466)   # the sizes sheets are rendered at
LEGACY_STATES = ["idle", "listening", "thinking", "saved", "working", "weather", "notes", "confirm",
                 "sleep", "dizzy", "fall", "wake"]
LOOP_MS = 2600


def rgb565(img) -> bytes:
    px = img.convert("RGB").tobytes()
    out = bytearray(len(px) // 3 * 2)
    for i in range(0, len(px), 3):
        r, g, b = px[i], px[i + 1], px[i + 2]
        v = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
        j = i // 3 * 2
        out[j] = v & 0xFF
        out[j + 1] = v >> 8
    return bytes(out)


def packed(img) -> bytes:
    """Version 2 frame: rows without their black ends."""
    import numpy as np
    px = np.asarray(img.convert("RGB"), dtype=np.uint16)
    v = ((px[..., 0] & 0xF8) << 8) | ((px[..., 1] & 0xFC) << 3) | (px[..., 2] >> 3)
    out = bytearray()
    for row in v:
        nz = np.flatnonzero(row)
        if len(nz) == 0:
            out += struct.pack("<HH", 0, 0)
            continue
        x0, x1 = int(nz[0]), int(nz[-1]) + 1
        out += struct.pack("<HH", x0, x1 - x0) + row[x0:x1].astype("<u2").tobytes()
    return struct.pack("<I", len(out)) + bytes(out)


BOX_MAGIC = b"PBOX"


def frame_pixels(img):
    """The frame as the keychain unpacks it: RGB565 values, rows x columns."""
    import numpy as np
    px = np.asarray(img.convert("RGB"), dtype=np.uint16)
    return ((px[..., 0] & 0xF8) << 8) | ((px[..., 1] & 0xFC) << 3) | (px[..., 2] >> 3)


def diff_box(before, cur) -> tuple[int, int, int, int]:
    """The box (x0, y0, x1, y1, ends exclusive) of the pixels that differ; (0, 0, 0, 0) when none do."""
    import numpy as np
    d = cur != before
    ys, xs = np.flatnonzero(d.any(axis=1)), np.flatnonzero(d.any(axis=0))
    return (int(xs[0]), int(ys[0]), int(xs[-1]) + 1, int(ys[-1]) + 1) if len(ys) else (0, 0, 0, 0)


def change_boxes(frames) -> list[tuple[int, int, int, int]]:
    """Per frame (27 Dec): the box of the pixels that differ from the frame before it, frame 0 against
    the last (the loop's wrap). Two frames in memory at a time (a 466 px face has 180 of 434 KB)."""
    out, first, prev = [], None, None
    for cur in frames:
        if first is None:
            first = cur
            out.append(None)
        else:
            out.append(diff_box(prev, cur))
        prev = cur
    if out:
        out[0] = diff_box(prev, first)
    return out


def box_table(boxes) -> bytes:
    """The table written after the frames: 8 bytes a frame, then "PBOX", u16 frames, u16 0."""
    return b"".join(struct.pack("<HHHH", *b) for b in boxes) + BOX_MAGIC + struct.pack("<HH", len(boxes), 0)


def read_boxes(data: bytes):
    """The box table of a .bin, or None (an older file: the keychain compares the frames itself)."""
    if len(data) < 22 or data[-8:-4] != BOX_MAGIC:
        return None
    n = struct.unpack_from("<H", data, len(data) - 4)[0]
    if n != struct.unpack_from("<H", data, 10)[0] or len(data) < 14 + 8 * n + 8:
        return None
    o = len(data) - 8 - 8 * n
    return [struct.unpack_from("<HHHH", data, o + 8 * i) for i in range(n)]


# ---- version 3 (27 Dec): 8-bit indexed frames, half the card bytes of version 2 -----------------------------
# The card is the face's bottleneck (1-bit SD bus at 40 MHz: Pip's 164 KB frames took 37-65 ms to read, frames ran
# late). Version 3 stores one byte a pixel: the frame's rows split into bands of PAL8_BAND_ROWS, each band with its
# own palette of up to 256 RGB565 colours shared by every frame of the file (a palette per frame shimmered; one per
# file doesn't). Chosen by an experiment on Pip and Juniper: ~83 KB a frame (Pip), PSNR ~35 dB, no dithering.
PAL8_BAND_ROWS = 64
PAL8_BANDS_MAX = 8      # the keychain's limit (466 rows / 64 = 8 bands, 4 KB of tables)
PAL8_SAMPLE = 600000    # pixels a band's palette is fitted on (a fixed random sample beyond that)


def to565(px):
    """RGB888 (..., 3) uint8 -> RGB565 values."""
    import numpy as np
    p = px.astype(np.uint16)
    return ((p[..., 0] & 0xF8) << 8) | ((p[..., 1] & 0xFC) << 3) | (p[..., 2] >> 3)


def dec565(v):
    """RGB565 values -> RGB888 (bits repeated into the low ones)."""
    import numpy as np
    v = np.asarray(v).astype(np.uint32)
    r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
    return np.stack([(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)], -1).astype(np.uint8)


def lab(rgb):
    """sRGB (..., 3) uint8 -> CIELAB (D65)."""
    import numpy as np
    c = rgb.astype(np.float32) / 255
    c = np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)
    m = np.array([[0.4124, 0.3576, 0.1805], [0.2126, 0.7152, 0.0722], [0.0193, 0.1192, 0.9505]], np.float32)
    xyz = c @ m.T / np.array([0.95047, 1.0, 1.08883], np.float32)
    f = np.where(xyz > 0.008856, np.cbrt(xyz), 7.787 * xyz + 16 / 116)
    return np.stack([116 * f[..., 1] - 16, 500 * (f[..., 0] - f[..., 1]), 200 * (f[..., 1] - f[..., 2])], -1)


def _nearest(pts, centres):
    """Index of the nearest centre for each point (squared distance), in pieces so memory stays small."""
    import numpy as np
    out = np.empty(len(pts), np.int64)
    cc = (centres * centres).sum(1)[None]
    for i in range(0, len(pts), 65536):
        p = pts[i:i + 65536]
        out[i:i + 65536] = ((p * p).sum(1)[:, None] - 2 * p @ centres.T + cc).argmin(1)
    return out


def _unique_colours(rgb):
    import numpy as np
    key = (rgb[:, 0].astype(np.int32) << 16) | (rgb[:, 1].astype(np.int32) << 8) | rgb[:, 2]
    u, inv, w = np.unique(key, return_inverse=True, return_counts=True)
    return np.stack([(u >> 16) & 255, (u >> 8) & 255, u & 255], 1).astype(np.uint8), inv.reshape(-1), w


def _median_cut(rgb, k):
    """k starting colours: Pillow's median cut when it's there (the experiment's), else the same idea in numpy."""
    import numpy as np
    try:
        from PIL import Image
        q = Image.fromarray(rgb[None]).quantize(colors=k, method=Image.Quantize.MEDIANCUT)
        return np.array(q.getpalette()[:3 * len(q.getcolors(1 << 20))], np.uint8).reshape(-1, 3)
    except ImportError:
        boxes = [rgb]
        while len(boxes) < k:
            i = max(range(len(boxes)), key=lambda j: len(boxes[j]) if len(boxes[j]) > 1 else -1)
            b = boxes[i]
            if len(b) < 2:
                break
            ch = int((b.max(0).astype(int) - b.min(0)).argmax())
            b = b[np.argsort(b[:, ch], kind="stable")]
            boxes[i:i + 1] = [b[:len(b) // 2], b[len(b) // 2:]]
        return np.array([b.mean(0) for b in boxes]).round().astype(np.uint8)


def pal8_palette(rgb, k: int = 255, iters: int = 8):
    """A band's palette from its pixels (N, 3): weighted k-means in CIELAB on the unique colours from a median-cut
    start, centres snapped to RGB565. Black (0x0000) is always entry 0; at most k + 1 entries."""
    import numpy as np
    if not len(rgb):
        return np.zeros(1, np.uint16)
    urgb, _, w = _unique_colours(rgb)
    pts, w = lab(urgb), w.astype(np.float32)
    if len(urgb) <= k:
        centres = pts.copy()
    else:
        centres = lab(_median_cut(rgb, k))
        for _ in range(iters):
            a = _nearest(pts, centres)
            s = np.zeros_like(centres)
            np.add.at(s, a, pts * w[:, None])
            n = np.bincount(a, w, len(centres))
            centres = np.where((n > 0)[:, None], s / np.maximum(n, 1e-9)[:, None], centres)
    # each centre becomes the weighted mean (in RGB) of the colours nearest it, then RGB565
    a = _nearest(pts, centres)
    s = np.zeros((len(centres), 3), np.float64)
    np.add.at(s, a, urgb * w[:, None])
    n = np.bincount(a, w, len(centres))
    rgbc = np.clip(np.round(s[n > 0] / n[n > 0][:, None]), 0, 255).astype(np.uint8)
    p = np.unique(to565(rgbc))
    return np.concatenate([[0], p[p != 0]]).astype(np.uint16)


def pal8_assign(rgb, pal):
    """Each pixel (N, 3) -> its palette index: the nearest colour in CIELAB; true black (RGB565 0) is index 0."""
    import numpy as np
    if not len(rgb):
        return np.zeros(0, np.uint8)
    urgb, inv, _ = _unique_colours(rgb)
    idx = _nearest(lab(urgb), lab(dec565(pal)))
    idx[to565(urgb) == 0] = 0
    return idx[inv].astype(np.uint8)


def lit_spans(v):
    """Per row (x0, x1) of the lit span of an RGB565 frame, as packed() trims it; (0, 0) for a dark row."""
    import numpy as np
    out = []
    for row in v:
        nz = np.flatnonzero(row)
        out.append((int(nz[0]), int(nz[-1]) + 1) if len(nz) else (0, 0))
    return out


def pal8_bands(h: int, band_rows: int = PAL8_BAND_ROWS) -> list[tuple[int, int]]:
    return [(y, min(h, y + band_rows)) for y in range(0, h, band_rows)]


def pal8_palettes(cells, band_rows: int = PAL8_BAND_ROWS, sample: int = PAL8_SAMPLE):
    """One palette per band for the whole file, from the lit spans of every frame (RGB888 h x w x 3 arrays)."""
    import numpy as np
    per_band = None
    for img in cells:
        v = to565(img)
        sp = lit_spans(v)
        if per_band is None:
            bands = pal8_bands(len(v), band_rows)
            per_band = [[] for _ in bands]
        for bi, (y0, y1) in enumerate(bands):
            for y in range(y0, y1):
                a, b = sp[y]
                if b > a:
                    per_band[bi].append(img[y, a:b])
    pals = []
    for px in per_band or []:
        px = np.concatenate(px) if px else np.zeros((0, 3), np.uint8)
        if len(px) > sample:
            px = px[np.random.default_rng(0).choice(len(px), sample, replace=False)]
        pals.append(pal8_palette(px))
    return pals


def pal8_block(pals, band_rows: int = PAL8_BAND_ROWS) -> bytes:
    """What follows a version 3 header: u16 band rows, u8 bands, per band u16 n + n RGB565 colours (little-endian,
    as version 2 frames hold their pixels)."""
    if not 0 < len(pals) <= PAL8_BANDS_MAX:
        raise SystemExit(f"--pal8: {len(pals)} bands of {band_rows} rows (the keychain takes 1 to {PAL8_BANDS_MAX})")
    out = struct.pack("<HB", band_rows, len(pals))
    for p in pals:
        if not 0 < len(p) <= 256:
            raise SystemExit(f"--pal8: a palette of {len(p)} colours (1 to 256)")
        out += struct.pack("<H", len(p)) + p.astype("<u2").tobytes()
    return out


def read_pal8_block(data: bytes, o: int = 14):
    """(band_rows, [palettes as lists of RGB565], offset of frame 0) of a version 3 file."""
    band_rows, bands = struct.unpack_from("<HB", data, o)
    o += 3
    pals = []
    for _ in range(bands):
        n = struct.unpack_from("<H", data, o)[0]
        pals.append(list(struct.unpack_from(f"<{n}H", data, o + 2)))
        o += 2 + 2 * n
    return band_rows, pals, o


def packed8(img, pals, band_rows: int = PAL8_BAND_ROWS):
    """Version 3 frame of an RGB888 h x w x 3 array: (bytes, the RGB565 frame the keychain unpacks). The rows are
    version 2's (the same lit spans) with a palette index a pixel instead of the pixel."""
    import numpy as np
    v = to565(img)
    shown = np.zeros_like(v)
    out = bytearray()
    for bi, (y0, y1) in enumerate(pal8_bands(len(v), band_rows)):
        pal = np.asarray(pals[bi], np.uint16)
        sp = lit_spans(v[y0:y1])
        rows = [img[y0 + i, a:b] for i, (a, b) in enumerate(sp)]
        idx_all = pal8_assign(np.concatenate(rows) if rows else np.zeros((0, 3), np.uint8), pal)
        k = 0
        for i, (a, b) in enumerate(sp):
            idx = idx_all[k:k + b - a]
            k += b - a
            out += struct.pack("<HH", a, b - a) + idx.tobytes()
            shown[y0 + i, a:b] = pal[idx]
    return struct.pack("<I", len(out)) + bytes(out), shown


def write_pal8(f, cells, w: int, h: int, n: int, loop_ms: int, band_rows: int = PAL8_BAND_ROWS):
    """A whole version 3 file: the header, the palettes (from every frame), the frames, the box table. cells() gives
    the RGB888 h x w x 3 frames afresh each call (it's read twice: for the palettes, then for the frames)."""
    pals = pal8_palettes(cells(), band_rows)
    f.write(b"PSPR" + struct.pack("<BBHHHH", 3, 1, w, h, n, loop_ms) + pal8_block(pals, band_rows))

    def shown():
        for img in cells():
            data, px = packed8(img, pals, band_rows)
            f.write(data)
            yield px   # the boxes of what the keychain shows, not of the source
    f.write(box_table(change_boxes(shown())))
    return pals


def shifted(img, up: int):
    if not up:
        return img
    from PIL import Image
    w, h = img.size
    out = Image.new("RGB", (w, h))
    out.paste(img.convert("RGB").crop((0, up, w, h)), (0, 0))
    return out


def rotated(img, cw: int):
    """Turn a frame clockwise by 0, 90 or 270 degrees."""
    if not cw:
        return img
    from PIL import Image
    return img.transpose({90: Image.Transpose.ROTATE_270, 270: Image.Transpose.ROTATE_90}[cw])


def _copy_state(out_dir: Path, src: str, dst: str, dim: float = 1.0, pack: bool = True) -> Path:
    """dst.bin from src.bin; with dim < 1 every pixel is scaled down (a dozing pal)."""
    data = (out_dir / f"{src}.bin").read_bytes()
    if dim < 1.0:
        import numpy as np
        ver, _, w, h, n, _ = struct.unpack_from("<BBHHHH", data, 4)
        out, o = bytearray(data[:14]), 14

        def scale(px: bytes) -> bytes:
            v = np.frombuffer(px, "<u2").astype(np.uint32)
            r_, g_, b_ = (v >> 11) & 31, (v >> 5) & 63, v & 31
            v = ((r_ * dim).astype(np.uint32) << 11) | ((g_ * dim).astype(np.uint32) << 5) | (b_ * dim).astype(np.uint32)
            return v.astype("<u2").tobytes()

        if ver == 3:   # 27 Dec: indexed frames dim through their palettes alone; the frames stay as they are
            band_rows, pals, o = read_pal8_block(data)
            out += struct.pack("<HB", band_rows, len(pals))
            for p in pals:
                out += struct.pack("<H", len(p)) + scale(struct.pack(f"<{len(p)}H", *p))
            data = bytes(out) + data[o:]
            n = 0
        for _ in range(n):
            if ver == 1:
                out += scale(data[o:o + w * h * 2]); o += w * h * 2
                continue
            size = struct.unpack_from("<I", data, o)[0]; o += 4
            end, fr = o + size, bytearray()
            while o < end:
                x0, cnt = struct.unpack_from("<HH", data, o); o += 4
                fr += struct.pack("<HH", x0, cnt) + scale(data[o:o + cnt * 2]); o += cnt * 2
            out += struct.pack("<I", len(fr)) + fr
        if ver != 3:
            data = bytes(out) + data[o:]   # the box table stays (dimming never makes two frames differ more)
    path = out_dir / f"{dst}.bin"
    path.write_bytes(data)
    return path


PREVIEW = 300


def write_preview(cell, out_dir: Path, shift_up: int = 0, rotate: int = 0, glass: bool = False) -> Path:
    """The pal's body (its non-black pixels) in a square with 8% room, scaled to
    PREVIEW px: the same crop the keychain makes when a set has no preview. A full-screen face (glass) is
    shown whole, cut round like the screen (23 Dec: its snow showed as a square-cornered white block in Faces)."""
    from PIL import Image, ImageDraw
    cell = rotated(shifted(cell, shift_up), rotate).convert("RGB")
    box = cell.point(lambda v: 255 if v > 24 else 0).convert("L").getbbox()
    if glass:
        big = cell.resize((PREVIEW * 4, PREVIEW * 4), Image.LANCZOS)
        mask = Image.new("L", big.size, 0)
        ImageDraw.Draw(mask).ellipse((0, 0, big.width - 1, big.height - 1), fill=255)
        round_ = Image.new("RGB", big.size)
        round_.paste(big, (0, 0), mask)
        cell = round_
        box = None
    if box:
        x0, y0, x1, y1 = box
        side = max(x1 - x0, y1 - y0) * 108 // 100
        cx, cy = (x0 + x1) // 2, (y0 + y1) // 2
        sq = Image.new("RGB", (side, side))
        sq.paste(cell.crop((cx - side // 2, cy - side // 2, cx - side // 2 + side, cy - side // 2 + side)), (0, 0))
        cell = sq
    cell = cell.resize((PREVIEW, PREVIEW), Image.LANCZOS)
    path = out_dir / "preview.bin"
    with open(path, "wb") as f:
        f.write(b"PSPR" + struct.pack("<BBHHHH", 1, 0, PREVIEW, PREVIEW, 1, 1000))
        f.write(rgb565(cell))
    return path


def fade_trim(means: list[float], dim: float = 0.75, most: float = 0.15) -> tuple[int, int]:
    """The frames to keep of a one-loop face: a fade in from black at the start and out to black at the end
    are cut (owner, 23 Dec 11:57 AM: "There's also a fade to black in between playing that I don't like").
    A frame counts as faded when its mean brightness is under dim x the median; at most most x n each end."""
    n = len(means)
    if n < 8:
        return 0, n
    ref = sorted(means)[n // 2] * dim
    cap = int(n * most)
    a = 0
    while a < cap and means[a] < ref:
        a += 1
    b = n
    while n - b < cap and means[b - 1] < ref:
        b -= 1
    return a, b


CLOCK_BAND = (95, 60, 370, 196)   # the home clock's digits on the 466 px screen (Oswald 180 px at 90%, baseline 187)


def lit_top(cells, margin: int = 2) -> int:
    """The first row any of the cells lights (the firmware's lit test), less a margin; 0 if the art reaches the top."""
    top = None
    for c in cells:
        g = c.convert("L").point(lambda v: 255 if v > 24 else 0)
        bb = g.getbbox()
        if bb:
            top = bb[1] if top is None else min(top, bb[1])
    return max(0, (top or 0) - margin)


def clock_overlap(cells) -> tuple[float, float]:
    """(lowest, average) share of the clock's digit band that the art covers, over full-screen (466 px) cells.
    Owner, 23 Dec 3:02 PM: "faces should always overlap with clocks", with the time still readable."""
    from PIL import ImageStat
    cov = [ImageStat.Stat(c.convert("L").crop(CLOCK_BAND).point(lambda v: 255 if v > 20 else 0)).mean[0] / 255 for c in cells]
    return (min(cov), sum(cov) / len(cov)) if cov else (0.0, 0.0)


def overlap_warning(lowest: float, average: float) -> str | None:
    if average < 0.01:
        return f"the art doesn't reach the clock (covers {average:.0%}): every face should overlap the digits a little"
    if average > 0.35:
        return f"the art hides most of the clock ({average:.0%} on average): the time should stay readable"
    return None


def convert(sheet_path: Path, dest: Path, name: str | None, frames: int | None,
            rows: int | None = None, pack: bool = True, shift_up: int = 0,
            rotate: int = 0, legacy: bool = False, loop_ms: int = LOOP_MS, keep_fades: bool = False,
            pal8: bool = False, band_rows: int = PAL8_BAND_ROWS) -> list[Path]:
    from PIL import Image  # needs: pip3 install pillow
    sheet = Image.open(sheet_path)
    w, h = sheet.size
    if rows is None and h in FRAME_SIZES and w % h == 0:
        rows = 1   # one loop (a face with no moods): stored once, as idle; every mood plays it
    if rows is None:   # 6 rows (the contract), 4 (reduced) or an older 12/11-row sheet
        fits = [r for r in (6, 4, 12, 11) if h % r == 0 and w % (h // r) == 0]
        rows = next((r for r in fits if h // r in FRAME_SIZES), fits[0] if fits else 6)
    states = ["idle"] if rows == 1 else REDUCED_STATES if rows == 4 else STATES if rows <= 6 and not legacy else LEGACY_STATES
    if not 0 < loop_ms <= 65535:
        raise SystemExit(f"--loop-ms {loop_ms}: one loop is 1 to 65535 ms (the file keeps it in 16 bits)")
    if h % rows:
        raise SystemExit(f"{sheet_path.name}: height {h} is not {rows} rows (use --rows for older sheets)")
    size = h // rows
    n = frames or w // size
    if n * size != w:
        raise SystemExit(f"{sheet_path.name}: width {w} is not a whole number of {size}px frames")
    first = 0
    if rows == 1 and not keep_fades:   # one loop: no fade to black between plays
        from PIL import ImageStat
        means = [ImageStat.Stat(sheet.crop((i * size, 0, (i + 1) * size, size)).convert("L")).mean[0] for i in range(n)]
        first, last = fade_trim(means)
        if (first, last) != (0, n):
            print(f"cut a fade: frames 0-{first - 1} and {last}-{n - 1} of {n} (the loop runs the same speed)"
                  if first and last < n else f"cut a fade: {n - (last - first)} of {n} frames")
            loop_ms = max(1, round(loop_ms * (last - first) / n))
            n = last - first
    top = 0   # a full-screen face keeps only the rows its art reaches (23 Dec: 466x466 frames were 434 KB each)
    if size == 466 and rows == 1:
        top = lit_top([sheet.crop((i * size, 0, (i + 1) * size, size)) for i in range(first, first + n)])
        if top:
            print(f"kept rows {top}-{size - 1}: frames {size}x{size - top}, {size * (size - top) * 2 // 1024} KB each")
    name = name or sheet_path.stem.replace("-sprites", "").lower()
    out_dir = dest / "puffs" / "sprites" / name
    out_dir.mkdir(parents=True, exist_ok=True)
    written = []
    for row, state in enumerate(states[:rows]):
        path = out_dir / f"{state}.bin"

        def cell_at(i):
            cell = shifted(sheet.crop((i * size, row * size + top, (i + 1) * size, (row + 1) * size)), shift_up)
            return rotated(cell, rotate)

        with open(path, "wb") as f:
            if pal8:   # version 3 (27 Dec): a palette index a pixel
                import numpy as np
                write_pal8(f, lambda: (np.asarray(cell_at(i).convert("RGB")) for i in range(first, first + n)),
                           size, size - top, n, loop_ms, band_rows)
                written.append(path)
                continue
            f.write(b"PSPR" + struct.pack("<BBHHHH", 2 if pack else 1, 0, size, size - top, n, loop_ms))

            def cells():
                for i in range(first, first + n):
                    cell = cell_at(i)
                    f.write(packed(cell) if pack else rgb565(cell))
                    yield frame_pixels(cell)
            f.write(box_table(change_boxes(cells())))   # after the frames: each frame's changed box
        written.append(path)
    # A small ready-cropped still for the Pals list (preview.bin, 300 px, one
    # RGB565 frame): the list then never decodes whole frames (9 Dec freeze)
    written.append(write_preview(sheet.crop((first * size, 0, (first + 1) * size, size)), out_dir, shift_up, rotate,
                                 glass=size == 466 and rows == 1))
    if size == 466 and rows == 1:   # a full-screen face is shown 1:1: check it against the clock
        lo, avg = clock_overlap([sheet.crop((i * size, 0, (i + 1) * size, size)) for i in range(first, first + n, max(1, n // 30))])
        print(f"clock: the art covers {avg:.0%} of the digits on average (at least {lo:.0%})")
        w = overlap_warning(lo, avg)
        if w:
            print("WARNING " + w)
    if rows == 4:   # fill in the two rows the reduced set leaves out
        written.append(_copy_state(out_dir, "listening", "thinking"))
        written.append(_copy_state(out_dir, "idle", "sleep", dim=0.45, pack=pack))
    # Optional 8-color sleep loop for the screen's low-power mode, next to the
    # sheet as <name>-sleep8.png (one row). Copied 1:1: every pixel is already
    # one of the 8 pure colors, which RGB565 holds exactly.
    s8 = sheet_path.with_name(f"{sheet_path.stem.replace('-sprites', '')}-sleep8.png")
    if s8.exists():
        img = Image.open(s8)
        sw, sh = img.size
        if sh != size or sw % size:
            raise SystemExit(f"{s8.name}: expected one row of {size}px frames, got {sw}x{sh}")
        path = out_dir / "sleep8.bin"
        with open(path, "wb") as f:
            f.write(b"PSPR" + struct.pack("<BBHHHH", 1, 0, size, size, sw // size, loop_ms))
            for i in range(sw // size):
                f.write(rgb565(rotated(img.crop((i * size, 0, (i + 1) * size, size)), rotate)))
        written.append(path)
    return written


def main(argv=None) -> int:
    p = argparse.ArgumentParser(description="Convert avatar sprite sheets for the Puffs keychain.")
    p.add_argument("sheet", type=Path)
    p.add_argument("dest", type=Path, help="the microSD card (e.g. /Volumes/PUFFS) or a folder")
    p.add_argument("--name", help="character folder name (default: from the file name, e.g. tansy)")
    p.add_argument("--rows", type=int, default=None, choices=[1, 4, 6, 8, 11, 12],
                   help="rows in the sheet (default: worked out; 1 = one loop, written once as idle; older sheets have 6 or 8)")
    p.add_argument("--frames", type=int, help="frames per state (default: worked out from the sheet)")
    p.add_argument("--legacy", action="store_true", help="an older 12-row sheet (saved, working, weather... rows)")
    fmt = p.add_mutually_exclusive_group()
    fmt.add_argument("--raw", action="store_true", help="write version 1 (full frames) for older firmware")
    fmt.add_argument("--v2", action="store_true", help="write version 2 (RGB565 rows without their black ends; the default)")
    fmt.add_argument("--pal8", action="store_true",
                     help="write version 3 (27 Dec): a palette index a pixel, about half of version 2's card bytes")
    p.add_argument("--pal-band", type=int, default=PAL8_BAND_ROWS,
                   help=f"--pal8: rows that share a palette (default {PAL8_BAND_ROWS}; at most {PAL8_BANDS_MAX} bands)")
    p.add_argument("--loop-ms", type=int, default=LOOP_MS,
                   help="one loop's length in ms (default 2600; a scene at its own timing, e.g. 75 frames at 200 ms: 15000)")
    p.add_argument("--keep-fades", action="store_true", help="one loop: keep a fade in/out from black at its ends (cut by default)")
    p.add_argument("--shift-up", type=int, default=0, help="move the picture up this many pixels")
    p.add_argument("--rotate", type=int, default=0, choices=[0, 90, 270],
                   help="turn frames clockwise (only for software-rotated firmware; see above)")
    a = p.parse_args(argv)
    files = convert(a.sheet, a.dest, a.name, a.frames, a.rows, not a.raw, a.shift_up, a.rotate, a.legacy, a.loop_ms, a.keep_fades,
                    pal8=a.pal8, band_rows=a.pal_band)
    total = sum(f.stat().st_size for f in files)
    print(f"wrote {len(files)} files, {total / 1048576:.1f} MB, to {files[0].parent}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
