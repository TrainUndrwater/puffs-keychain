#!/usr/bin/env python3
"""Rebuild the pictures in docs/guide/ from the avatar sprite sheets.

    pip3 install pillow
    python3 tools/make_guide_images.py

For each character: a still of every pose (PNG) and, for the first character,
a small looping animation of every pose (GIF). Run it again whenever the
sheets in avatar/sheets/ change.
"""
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
STATES = ["idle", "listening", "thinking", "saved", "working", "weather", "notes", "confirm",
          "sleep", "dizzy", "fall"]
CHARACTERS = ["tansy", "flurry", "juniper"]
OUT = ROOT / "docs" / "guide"
SIZE = 160


def frames(sheet: Image.Image, row: int, cell: int):
    n = sheet.width // cell
    return [sheet.crop((i * cell, row * cell, (i + 1) * cell, (row + 1) * cell)).convert("RGB")
            .resize((SIZE, SIZE), Image.LANCZOS) for i in range(n)]


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    for ci, name in enumerate(CHARACTERS):
        sheet = Image.open(ROOT / "avatar" / "sheets" / f"{name}.png")
        cell = sheet.height // len(STATES)
        for row, state in enumerate(STATES):
            fr = frames(sheet, row, cell)
            fr[len(fr) // 3].save(OUT / f"{name}-{state}.png", optimize=True)
            if ci == 0:   # animations for the first character only, to keep the folder small
                fr[0].save(OUT / f"{name}-{state}.gif", save_all=True, append_images=fr[1:],
                           duration=2600 // len(fr), loop=0, optimize=True)
        s8 = ROOT / "avatar" / "sheets" / f"{name}-sleep8.png"
        if s8.exists():   # 8-color doze frame, shown 1:1 so the dither reads right
            img = Image.open(s8).convert("RGB")
            img.crop((0, 0, img.height, img.height)).save(OUT / f"{name}-sleep8.png", optimize=True)
    for mock in (ROOT / "avatar" / "nav").glob("*.png"):
        if mock.name in ("1-tray-grey-card.png", "2-notetaker-amber-rec.png", "3-chat-big-bubbles.png",
                         "4-settings.png", "5-drag-midway.png"):
            img = Image.open(mock).convert("RGB")
            img.thumbnail((360, 360))
            img.save(OUT / f"screen-{mock.stem}.png", optimize=True)
    print(f"wrote {len(list(OUT.iterdir()))} files to {OUT}")


if __name__ == "__main__":
    main()
