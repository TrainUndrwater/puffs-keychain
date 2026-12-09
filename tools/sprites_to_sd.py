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
as thinking and idle as talking. The row count is worked out from the sheet. Each row is one 2.6 second loop. 320 px frames with 48 frames each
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


def convert(sheet_path: Path, dest: Path, name: str | None, frames: int | None,
            rows: int | None = None, pack: bool = True, shift_up: int = 0,
            rotate: int = 0, legacy: bool = False) -> list[Path]:
    from PIL import Image  # needs: pip3 install pillow
    sheet = Image.open(sheet_path)
    w, h = sheet.size
    if rows is None:   # 6 rows (the contract), or an older 12/11-row sheet: whichever gives square frames
        rows = next((r for r in (6, 12, 11) if h % r == 0 and w % (h // r) == 0), 6)
    states = STATES if rows <= 6 and not legacy else LEGACY_STATES
    if h % rows:
        raise SystemExit(f"{sheet_path.name}: height {h} is not {rows} rows (use --rows for older sheets)")
    size = h // rows
    n = frames or w // size
    if n * size != w:
        raise SystemExit(f"{sheet_path.name}: width {w} is not a whole number of {size}px frames")
    name = name or sheet_path.stem.replace("-sprites", "").lower()
    out_dir = dest / "puffs" / "sprites" / name
    out_dir.mkdir(parents=True, exist_ok=True)
    written = []
    for row, state in enumerate(states[:rows]):
        path = out_dir / f"{state}.bin"
        with open(path, "wb") as f:
            f.write(b"PSPR" + struct.pack("<BBHHHH", 2 if pack else 1, 0, size, size, n, LOOP_MS))
            for i in range(n):
                cell = shifted(sheet.crop((i * size, row * size, (i + 1) * size, (row + 1) * size)), shift_up)
                cell = rotated(cell, rotate)
                f.write(packed(cell) if pack else rgb565(cell))
        written.append(path)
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
            f.write(b"PSPR" + struct.pack("<BBHHHH", 1, 0, size, size, sw // size, LOOP_MS))
            for i in range(sw // size):
                f.write(rgb565(rotated(img.crop((i * size, 0, (i + 1) * size, size)), rotate)))
        written.append(path)
    return written


def main(argv=None) -> int:
    p = argparse.ArgumentParser(description="Convert avatar sprite sheets for the Puffs keychain.")
    p.add_argument("sheet", type=Path)
    p.add_argument("dest", type=Path, help="the microSD card (e.g. /Volumes/PUFFS) or a folder")
    p.add_argument("--name", help="character folder name (default: from the file name, e.g. tansy)")
    p.add_argument("--rows", type=int, default=None, choices=[6, 8, 11, 12],
                   help="rows in the sheet (default: worked out; older sheets have 6 or 8)")
    p.add_argument("--frames", type=int, help="frames per state (default: worked out from the sheet)")
    p.add_argument("--legacy", action="store_true", help="an older 12-row sheet (saved, working, weather... rows)")
    p.add_argument("--raw", action="store_true", help="write version 1 (full frames) for older firmware")
    p.add_argument("--shift-up", type=int, default=0, help="move the picture up this many pixels")
    p.add_argument("--rotate", type=int, default=0, choices=[0, 90, 270],
                   help="turn frames clockwise (only for software-rotated firmware; see above)")
    a = p.parse_args(argv)
    files = convert(a.sheet, a.dest, a.name, a.frames, a.rows, not a.raw, a.shift_up, a.rotate, a.legacy)
    total = sum(f.stat().st_size for f in files)
    print(f"wrote {len(files)} files, {total / 1048576:.1f} MB, to {files[0].parent}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
