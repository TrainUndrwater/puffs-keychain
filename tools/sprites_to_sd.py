#!/usr/bin/env python3
"""
Turn a sprite sheet from the avatar page into files the keychain plays.

    pip3 install pillow
    python3 tools/sprites_to_sd.py ~/Downloads/tansy-sprites.png  /Volumes/PUFFS
    python3 tools/sprites_to_sd.py ~/Downloads/flurry-sprites.png /Volumes/PUFFS

Export the sheet from the avatar page ("Render sheet", then save). It has one
row per state, in this order: idle, listening, thinking, saved, working,
weather, notes, confirm, sleep, dizzy, fall, and optionally wake (a one-shot
wake-up: z's fade, head shake, wave). The row count is worked out from the
sheet; older sheets may need --rows 6 or 8. Each row is one 2.6 second loop. 320 px frames with 48 frames each
play smoothly (about 16 fps from the card); 12 frames each looks choppy.

If <name>-sleep8.png sits next to the sheet (an 8-color dithered sleep loop
for the screen's low-power mode), it becomes sleep8.bin too.

This writes puffs/sprites/<name>/<state>.bin on the microSD card (the second
argument is the card, or any folder). Then pick the character on the device
with CONFIG_PUFFS_SPRITE_SET (default "tansy"). If the files are missing, the
keychain falls back to the simple drawn critter.

File format (little-endian): "PSPR", version u8 = 1, format u8 (0 = RGB565),
width u16, height u16, frames u16, loop_ms u16, then the frames, row by row.
"""
from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path

STATES = ["idle", "listening", "thinking", "saved", "working", "weather", "notes", "confirm",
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


def convert(sheet_path: Path, dest: Path, name: str | None, frames: int | None,
            rows: int | None = None) -> list[Path]:
    from PIL import Image  # needs: pip3 install pillow
    sheet = Image.open(sheet_path)
    w, h = sheet.size
    if rows is None:   # 12 rows (with wake) or 11: whichever gives square frames
        rows = next((r for r in (12, 11) if h % r == 0 and w % (h // r) == 0), 11)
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
    for row, state in enumerate(STATES[:rows]):
        path = out_dir / f"{state}.bin"
        with open(path, "wb") as f:
            f.write(b"PSPR" + struct.pack("<BBHHHH", 1, 0, size, size, n, LOOP_MS))
            for i in range(n):
                f.write(rgb565(sheet.crop((i * size, row * size, (i + 1) * size, (row + 1) * size))))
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
                f.write(rgb565(img.crop((i * size, 0, (i + 1) * size, size))))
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
    a = p.parse_args(argv)
    files = convert(a.sheet, a.dest, a.name, a.frames, a.rows)
    total = sum(f.stat().st_size for f in files)
    print(f"wrote {len(files)} files, {total / 1048576:.1f} MB, to {files[0].parent}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
