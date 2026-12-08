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

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
PAGE = ROOT / "docs" / "guide.html"
STATES = ["idle", "listening", "thinking", "saved", "working", "weather", "notes", "confirm",
          "sleep", "dizzy", "fall"]
CHARACTERS = ["tansy", "flurry", "juniper"]
SIZE = 160
FONT = ROOT / "tools" / "fonts" / "Montserrat-Bold.ttf"   # same face as the keychain's chat text
C_YOU, C_PAL, C_PAL_INK, C_TEXT, C_MUTED = "#EE8A2A", "#F3EDE4", "#2A2724", "#F3EDE4", "#BDB3A6"


def uri(img: Image.Image, fmt: str, **kw) -> str:
    b = io.BytesIO()
    img.save(b, fmt, **kw)
    return f"data:image/{fmt.lower()};base64," + base64.b64encode(b.getvalue()).decode()


# ------------------------------------------------- screen mockups (466 x 466)

def font(px):
    return ImageFont.truetype(str(FONT), px)


def pose(name: str, state: str, frame: int = 4) -> Image.Image:
    sheet = Image.open(ROOT / "avatar" / "sheets" / f"{name}.png").convert("RGB")
    cell = sheet.height // len(STATES)
    row = STATES.index(state)
    return sheet.crop((frame * cell, row * cell, (frame + 1) * cell, (row + 1) * cell)).resize((320, 320), Image.LANCZOS)


def round_screen(img: Image.Image) -> Image.Image:
    """Black outside the circle, like the real round display."""
    mask = Image.new("L", img.size, 0)
    ImageDraw.Draw(mask).ellipse((0, 0, img.width - 1, img.height - 1), fill=255)
    out = Image.new("RGB", img.size, "#000000")
    out.paste(img, (0, 0), mask)
    return out


def home(state="idle", status: str = "", name="tansy", ring: str = "") -> Image.Image:
    img = Image.new("RGB", (466, 466), "#000000")
    img.paste(pose(name, state), (73, 50 if status else 73))
    d = ImageDraw.Draw(img)
    if ring:
        d.ellipse((6, 6, 459, 459), outline=ring, width=8)
    if status:
        y = 372
        for line in status.split("\n"):
            w = d.textlength(line, font=font(20))
            d.text(((466 - w) / 2, y), line, font=font(20), fill=C_MUTED)
            y += 28
    return round_screen(img)


def wrap(d, text, f, width):
    words, lines, cur = text.split(), [], ""
    for w in words:
        t = (cur + " " + w).strip()
        if d.textlength(t, font=f) <= width:
            cur = t
        else:
            lines.append(cur)
            cur = w
    return lines + [cur]


def chat(pairs, mini_state="idle", name="tansy", typing_cut: int = 0) -> Image.Image:
    """Chat sheet: bubbles above, the critter shrunk to the bottom."""
    img = Image.new("RGB", (466, 466), "#000000")
    d = ImageDraw.Draw(img)
    f = font(22)
    blocks = []
    for you, pal in pairs:
        blocks.append((you, True))
        if pal is not None:
            blocks.append((pal, False))
    y = 340
    for text, you in reversed(blocks):     # newest at the bottom, stacked upward
        lines = wrap(d, text, f, 226)
        h = len(lines) * 29 + 26
        w = max(d.textlength(l, font=f) for l in lines) + 44 if you else 270
        cx = 233 + (26 if you else -26)
        y -= h
        d.rounded_rectangle((cx - w / 2, y, cx + w / 2, y + h), radius=h / 2 if you else 28,
                            fill=C_YOU if you else C_PAL)
        for i, l in enumerate(lines):
            lw = d.textlength(l, font=f)
            d.text((cx - lw / 2, y + 13 + i * 29), l, font=f, fill="#FFFFFF" if you else C_PAL_INK)
        y -= 14
    fade = Image.linear_gradient("L").resize((466, 120)).transpose(Image.FLIP_TOP_BOTTOM)
    img.paste(Image.new("RGB", (466, 120), "#000000"), (0, 0), fade)
    mini = pose(name, mini_state).resize((112, 112), Image.LANCZOS)
    img.paste(mini, (177, 346))
    return round_screen(img)


def tray() -> Image.Image:
    img = Image.open(ROOT / "avatar" / "nav" / "1-tray-grey-card.png").convert("RGB")
    return img


MOCKS = {
    "mock-home": lambda: home(),
    "mock-chat": lambda: chat([("Add oat milk to my list", "Done, oat milk is on your shopping list."),
                               ("What's the weather?", "Rain after 3, so grab the umbrella.")]),
    "mock-live": lambda: chat([("Add oat milk to my list", "Done, oat milk is on your shopping list."),
                               ("What's on my calendar", None)], mini_state="listening"),
    "mock-working": lambda: chat([("Find my notes from Tuesday", "...")], mini_state="working"),
    "mock-status": lambda: home(status="84%  |  0 waiting  |  Wi-Fi\n48° F, rain after 3"),
    "mock-dizzy": lambda: home("dizzy", status="Whoa... so dizzy"),
    "mock-fall": lambda: home("fall", status="Oof!"),
    "mock-asking": lambda: home("listening", ring="#C9A8FF"),
    "mock-notes": lambda: home("notes", ring="#FF4D5E"),
    "mock-privacy": lambda: home("sleep", status="Privacy on: not recording"),
}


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
    for key, make in MOCKS.items():
        images[key] = uri(make().resize((240, 240), Image.LANCZOS), "JPEG", quality=82)
    for key, stem in {"mock-tray": "1-tray-grey-card", "mock-notetaker": "2-notetaker-amber-rec"}.items():
        img = Image.open(ROOT / "avatar" / "nav" / f"{stem}.png").convert("RGB")
        img.thumbnail((240, 240))
        images[key] = uri(img, "JPEG", quality=82)
    page = PAGE.read_text()
    block = "/*IMAGES*/" + json.dumps(images) + "/*END*/"
    page, n = re.subn(r"/\*IMAGES\*/.*?/\*END\*/", lambda m: block, page, flags=re.S)
    if n != 1:
        raise SystemExit("docs/guide.html is missing the /*IMAGES*/ ... /*END*/ markers")
    PAGE.write_text(page)
    print(f"embedded {len(images)} pictures, page is {PAGE.stat().st_size / 1e6:.1f} MB")


if __name__ == "__main__":
    main()
