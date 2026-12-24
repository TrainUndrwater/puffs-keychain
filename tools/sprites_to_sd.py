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
argument is the card, or any folder). Then pick the character on the device
with CONFIG_PUFFS_SPRITE_SET (default "tansy"). If the files are missing, the
keychain falls back to the simple drawn critter.

File format (little-endian): "PSPR", version u8, format u8 (0 = RGB565),
width u16, height u16, frames u16, loop_ms u16, then the frames.
  version 1: each frame is width x height RGB565 pixels, row by row.
  version 2 (--packed, the default): each frame is u32 byte count, then per
    row u16 first x, u16 count and that many RGB565 pixels. The black at both
    ends of every row is left out (it's pixels off on the AMOLED), so frames
    are about 40% of the size and read from the card that much faster.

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
        data = bytes(out)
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
            rotate: int = 0, legacy: bool = False, loop_ms: int = LOOP_MS, keep_fades: bool = False) -> list[Path]:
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
        with open(path, "wb") as f:
            f.write(b"PSPR" + struct.pack("<BBHHHH", 2 if pack else 1, 0, size, size - top, n, loop_ms))
            for i in range(first, first + n):
                cell = shifted(sheet.crop((i * size, row * size + top, (i + 1) * size, (row + 1) * size)), shift_up)
                cell = rotated(cell, rotate)
                f.write(packed(cell) if pack else rgb565(cell))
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
    p.add_argument("--raw", action="store_true", help="write version 1 (full frames) for older firmware")
    p.add_argument("--loop-ms", type=int, default=LOOP_MS,
                   help="one loop's length in ms (default 2600; a scene at its own timing, e.g. 75 frames at 200 ms: 15000)")
    p.add_argument("--keep-fades", action="store_true", help="one loop: keep a fade in/out from black at its ends (cut by default)")
    p.add_argument("--shift-up", type=int, default=0, help="move the picture up this many pixels")
    p.add_argument("--rotate", type=int, default=0, choices=[0, 90, 270],
                   help="turn frames clockwise (only for software-rotated firmware; see above)")
    a = p.parse_args(argv)
    files = convert(a.sheet, a.dest, a.name, a.frames, a.rows, not a.raw, a.shift_up, a.rotate, a.legacy, a.loop_ms, a.keep_fades)
    total = sum(f.stat().st_size for f in files)
    print(f"wrote {len(files)} files, {total / 1048576:.1f} MB, to {files[0].parent}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
