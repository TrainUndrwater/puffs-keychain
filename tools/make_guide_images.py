#!/usr/bin/env python3
"""Embed the critter pictures in docs/guide.html, so the page works on its own.

    pip3 install pillow
    python3 tools/make_guide_images.py

Reads the sprite sheets in avatar/sheets/ (and the screen mocks in
avatar/nav/), makes a small looping animation of every pose for every
critter, and writes them into the page as data URIs between the
/*IMAGES*/ and /*END*/ markers. Run it again whenever the sheets change.
"""
import base64
import io
import json
import re
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
PAGE = ROOT / "docs" / "guide.html"
STATES = ["idle", "listening", "thinking", "saved", "working", "weather", "notes", "confirm",
          "sleep", "dizzy", "fall"]
CHARACTERS = ["tansy", "flurry", "juniper"]
SCREENS = {"chat": "3-chat-big-bubbles", "tray": "1-tray-grey-card",
           "notetaker": "2-notetaker-amber-rec", "settings": "4-settings"}
SIZE = 160


def uri(img: Image.Image, fmt: str, **kw) -> str:
    b = io.BytesIO()
    img.save(b, fmt, **kw)
    return f"data:image/{fmt.lower()};base64," + base64.b64encode(b.getvalue()).decode()


def main() -> None:
    images = {}
    for name in CHARACTERS:
        sheet = Image.open(ROOT / "avatar" / "sheets" / f"{name}.png")
        cell = sheet.height // len(STATES)
        n = sheet.width // cell
        for row, state in enumerate(STATES):
            fr = [sheet.crop((i * cell, row * cell, (i + 1) * cell, (row + 1) * cell)).convert("RGB")
                  .resize((SIZE, SIZE), Image.LANCZOS) for i in range(n)]
            images[f"{name}-{state}"] = uri(fr[0], "WEBP", save_all=True, append_images=fr[1:],
                                            duration=2600 // n, loop=0, quality=60, method=6)
        s8 = ROOT / "avatar" / "sheets" / f"{name}-sleep8.png"
        if s8.exists():   # 8-color doze frame, lossless so the dither survives
            img = Image.open(s8).convert("RGB")
            images[f"{name}-sleep8"] = uri(img.crop((0, 0, img.height, img.height)), "PNG", optimize=True)
    for key, stem in SCREENS.items():
        img = Image.open(ROOT / "avatar" / "nav" / f"{stem}.png").convert("RGB")
        img.thumbnail((400, 400))
        images[f"screen-{key}"] = uri(img, "JPEG", quality=78)
    page = PAGE.read_text()
    block = "/*IMAGES*/" + json.dumps(images) + "/*END*/"
    page, n = re.subn(r"/\*IMAGES\*/.*?/\*END\*/", lambda m: block, page, flags=re.S)
    if n != 1:
        raise SystemExit("docs/guide.html is missing the /*IMAGES*/ ... /*END*/ markers")
    PAGE.write_text(page)
    print(f"embedded {len(images)} pictures, page is {PAGE.stat().st_size / 1e6:.1f} MB")


if __name__ == "__main__":
    main()
