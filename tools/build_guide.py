#!/usr/bin/env python3
"""Build the feature guide: docs/GUIDE.md, docs/guide.html and docs/guide-images/.

    pip3 install pillow
    python3 tools/build_guide.py

One source for both files. The screen mockups are drawn here (466 x 466, the
keychain's size) from the critter sprite sheets in avatar/sheets/. guide.html
has every picture written straight into the page (no script needed, so it
shows up in any viewer), and GUIDE.md points at the same pictures saved in
docs/guide-images/. Run it again whenever a feature or a sheet changes.
"""
import base64
import html
import io
import math
import re
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
DOCS = ROOT / "docs"
IMGDIR = DOCS / "guide-images"
STATES = ["idle", "listening", "thinking", "saved", "working", "weather", "notes", "confirm",
          "sleep", "dizzy", "fall", "wake"]   # wake: optional 12th row
CHARACTERS = [("tansy", "Tansy the fox"), ("flurry", "Flurry the snowman"), ("juniper", "Juniper the reindeer")]
FONT = ROOT / "tools" / "fonts" / "Montserrat-Bold.ttf"   # stands in for every face (the keychain also uses Inter)
C_PAL_INK, C_MUTED, C_CREAM = "#2A2724", "#BDB3A6", "#F3EDE4"
GREEN = "#34D36B"        # Recording (always-on): edge ring and word (avatar.c COL_AON)
VOICE = "#C98BE6"        # talk: purple voice arc (sprites.h SPRITES_VOICE_RGB)
YOU_BLUE = "#0A84FF"     # chat: your bubbles (nav.c CHAT_C_YOU)
PAL_GREY = "#262628"     # chat: the pal's bubbles (nav.c CHAT_C_PAL)
TIME_GREY = "#8E8E93"    # chat: timestamp, typing dots


# ------------------------------------------------------------ drawing helpers

def font(px):
    return ImageFont.truetype(str(FONT), px)


def pose(name: str, state: str, frame: int = 4, size: int = 320) -> Image.Image:
    sheet = Image.open(ROOT / "avatar" / "sheets" / f"{name}.png").convert("RGB")
    cell = sheet_cell(sheet)
    row = STATES.index(state)
    return sheet.crop((frame * cell, row * cell, (frame + 1) * cell, (row + 1) * cell)).resize((size, size), Image.LANCZOS)


def sheet_cell(sheet) -> int:
    """Frame size: sheets have 12 rows (with the one-shot wake) or 11."""
    w, h = sheet.size
    return next((h // r for r in (12, 11) if h % r == 0 and w % (h // r) == 0), h // 11)


def round_screen(img: Image.Image) -> Image.Image:
    """Black outside the circle, like the real round display."""
    mask = Image.new("L", img.size, 0)
    ImageDraw.Draw(mask).ellipse((0, 0, img.width - 1, img.height - 1), fill=255)
    out = Image.new("RGB", img.size, "#000000")
    out.paste(img, (0, 0), mask)
    return out


def ctext(d, y, text, f, fill, cx=233):
    w = d.textlength(text, font=f)
    d.text((cx - w / 2, y), text, font=f, fill=fill)


def battery_icon(d, x, y, col=GREEN, s=1.0):
    d.rounded_rectangle((x, y, x + 34 * s, y + 18 * s), radius=4 * s, outline=col, width=round(3 * s))
    d.rectangle((x + 35 * s, y + 5 * s, x + 38 * s, y + 13 * s), fill=col)
    d.rectangle((x + 5 * s, y + 5 * s, x + 29 * s, y + 13 * s), fill=col)


def wifi_icon(d, cx, by, col=C_CREAM, s=1.0):
    for r in (6, 13, 20):
        r *= s
        d.arc((cx - r, by - r, cx + r, by + r), 225, 315, fill=col, width=round(4 * s))
    d.ellipse((cx - 3 * s, by - 3 * s, cx + 3 * s, by + 3 * s), fill=col)


def recording(d):
    """Recording (always-on) on home: a solid black slice straight across the
    bottom with 'Recording' in heavy green letters on it (Inter Black 24 on
    the keychain), and a thick green ring round the edge drawn on top."""
    d.rectangle((0, 466 - 56, 466, 466), fill="#000000")
    ctext(d, 466 - 56 + 2, "Recording", font(24), GREEN)
    d.ellipse((1, 1, 464, 464), outline=GREEN, width=14)


def voice_arc(img, level=0.8):
    """Holding BOOT: a purple band on the top-right edge with five fat white
    level bars inside it and a purple mic badge (sprites.c voice_draw)."""
    cx = cy = 233
    R, band = 233 - 12, 58
    ri, rm = R - band, R - band / 2
    a0, a1 = 12, 78                       # degrees above the horizontal
    m = Image.new("L", img.size, 0)
    md = ImageDraw.Draw(m)
    md.pieslice((cx - R, cy - R, cx + R, cy + R), -a1, -a0, fill=255)
    md.ellipse((cx - ri, cy - ri, cx + ri, cy + ri), fill=0)
    for a in (a0, a1):                    # round ends
        x, y = cx + rm * math.cos(math.radians(a)), cy - rm * math.sin(math.radians(a))
        md.ellipse((x - band / 2, y - band / 2, x + band / 2, y + band / 2), fill=255)
    img.paste(Image.new("RGB", img.size, VOICE), (0, 0), m)
    d = ImageDraw.Draw(img)
    bar_r = 6
    maxhl = band / 2 - bar_r - 2
    for i, w in enumerate((0.75, 0.95, 1.0, 0.9, 0.8)):
        a = math.radians(a1 - (a1 - a0) * (i + 1) / 6)
        hl = 1 + level * w * maxhl
        lo, hi = max(rm - hl, ri + bar_r + 3), min(rm + hl, R - bar_r - 3)
        p0 = (cx + lo * math.cos(a), cy - lo * math.sin(a))
        p1 = (cx + hi * math.cos(a), cy - hi * math.sin(a))
        d.line((p0, p1), fill="#FFFFFF", width=bar_r * 2)
        for x, y in (p0, p1):
            d.ellipse((x - bar_r, y - bar_r, x + bar_r, y + bar_r), fill="#FFFFFF")
    bx, by = cx + (ri - 38) * 0.7071, cy - (ri - 38) * 0.7071
    d.ellipse((bx - 27, by - 27, bx + 27, by + 27), fill=VOICE)
    k = 1.35                              # the mic glyph: capsule, holder, stem, foot
    d.rounded_rectangle((bx - 5 * k, by - 12.5 * k, bx + 5 * k, by + 4.5 * k), radius=5 * k, fill="#FFFFFF")
    d.arc((bx - 9.5 * k, by - 10 * k, bx + 9.5 * k, by + 8.5 * k), 0, 180, fill="#FFFFFF", width=round(2 * k))
    d.rectangle((bx - 1.2 * k, by + 8 * k, bx + 1.2 * k, by + 12 * k), fill="#FFFFFF")
    d.rectangle((bx - 5.5 * k, by + 11 * k, bx + 5.5 * k, by + 13.5 * k), fill="#FFFFFF")


def one_sec(d, heard):
    """After you let go: a cream 'One sec...' bubble by the pal's head, and
    the words the Mac heard on a black pill at the bottom (avatar.c build_talk)."""
    f = font(22)
    t = "One sec…"
    w, h = d.textlength(t, font=f) + 44, 52
    x, y = 233 + 78 - w / 2, 233 - 150 - h / 2
    d.rounded_rectangle((x, y, x + w, y + h), radius=26, fill=C_CREAM)
    d.text((x + 22, y + 13), t, font=f, fill=C_PAL_INK)
    for (dx, dy), r in (((34, -112), 7), ((18, -98), 4.5)):
        d.ellipse((233 + dx - r, 233 + dy - r, 233 + dx + r, 233 + dy + r), fill=C_CREAM)
    f = font(19)
    lines = wrap(d, heard, f, 276)[:2]
    d.rounded_rectangle((83, 408 - 60, 383, 408), radius=14, fill="#000000")
    for i, l in enumerate(lines):
        ctext(d, 408 - 60 + 6 + i * 24 + (12 if len(lines) == 1 else 0), l, f, C_CREAM)


def home(state="idle", name="tansy", aon=False, voice=False, heard="") -> Image.Image:
    img = Image.new("RGB", (466, 466), "#000000")
    img.paste(pose(name, state), (73, 73))
    if voice:
        voice_arc(img)
    d = ImageDraw.Draw(img)
    if heard:
        one_sec(d, heard)
    if aon:
        recording(d)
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


def chat(pairs, typing=False) -> Image.Image:
    """The chat sheet, like iMessage: black, your bubbles blue on the right,
    the pal's dark grey on the left with a tail on the last of a run, one grey
    timestamp, typing dots while the pal thinks, a grabber at the bottom."""
    img = Image.new("RGB", (466, 466), "#000000")
    d = ImageDraw.Draw(img)
    f = font(22)
    blocks = []
    for you, pal in pairs:
        blocks.append((you, True))
        if pal is not None:
            blocks.append((pal, False))
    y = 388
    if typing:                                      # the pal is thinking
        d.rounded_rectangle((40, y - 46, 132, y), radius=23, fill=PAL_GREY)
        for i in range(3):
            d.ellipse((60 + i * 20, y - 29, 72 + i * 20, y - 17), fill=TIME_GREY)
        y -= 46 + 10
    for text, you in reversed(blocks):              # newest at the bottom, stacked upward
        lines = wrap(d, text, f, 300)
        h = len(lines) * 28 + 22
        w = max(d.textlength(l, font=f) for l in lines) + 36
        x0 = 446 - 20 - w if you else 40
        y -= h
        d.rounded_rectangle((x0, y, x0 + w, y + h), radius=min(h / 2, 23), fill=YOU_BLUE if you else PAL_GREY)
        tx = x0 + w - 4 if you else x0 + 4          # Apple's little tail at the bottom corner
        d.polygon([(tx, y + h - 18), (tx + (14 if you else -14), y + h), (tx - (10 if you else -10), y + h - 2)],
                  fill=YOU_BLUE if you else PAL_GREY)
        for i, l in enumerate(lines):
            d.text((x0 + 18, y + 10 + i * 28), l, font=f, fill="#FFFFFF")
        y -= 10
    ctext(d, y - 28, "Today 9:41 PM", font(16), TIME_GREY)
    fade = Image.linear_gradient("L").resize((466, 90)).transpose(Image.FLIP_TOP_BOTTOM)
    img.paste(Image.new("RGB", (466, 90), "#000000"), (0, 0), fade)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((173, 430, 293, 435), radius=3, fill="#9A9A9A")
    return round_screen(img)


def gear_icon(d, cx, cy, col, bg, s=1.0):
    pts = []
    for i in range(16):
        r = (19 if i % 2 == 0 else 14) * s
        a = math.pi * 2 * i / 16
        pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    d.polygon(pts, fill=col)
    d.ellipse((cx - 11 * s, cy - 11 * s, cx + 11 * s, cy + 11 * s), fill=col)
    d.ellipse((cx - 6 * s, cy - 6 * s, cx + 6 * s, cy + 6 * s), fill=bg)


def apps(rec=True) -> Image.Image:
    """Swipe up on home: the Apps page. Status bar (Wi-Fi, time, battery, and a
    green dot while Recording is on) and three tiles (nav.c build_apps)."""
    img = Image.new("RGB", (466, 466), "#000000")
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((206, 28, 260, 33), radius=3, fill="#8E8A86")     # grabber: pull down to close
    ft = font(36)
    t = "9:41"
    w = 40 + 14 + d.textlength(t, font=ft) + 14 + 40 + (14 + 14 if rec else 0)
    x = 233 - w / 2
    wifi_icon(d, x + 20, 80, "#FFFFFF", s=1.3)
    x += 40 + 14
    d.text((x, 66 - 22), t, font=ft, fill="#FFFFFF")
    x += d.textlength(t, font=ft) + 14
    battery_icon(d, x, 57, GREEN, s=1.0)
    x += 40 + 14
    if rec:
        d.ellipse((x, 59, x + 14, 73), fill=GREEN)
    tiles = (("Chat", "#F2A33A"), ("Pals", "#2A2724"), ("Settings", "#8E8A86"))
    for i, (name, col) in enumerate(tiles):
        cx, cy = 109 + i * 124, 160
        d.rounded_rectangle((cx - 58, cy - 58, cx + 58, cy + 58), radius=18, fill=col)
        if name == "Chat":                 # an iMessage-style oval bubble with a small tail
            d.polygon([(cx - 26, cy + 7), (cx - 11, cy + 22), (cx - 26, cy + 37), (cx - 41, cy + 22)], fill="#FFFFFF")
            d.ellipse((cx - 43, cy - 38, cx + 43, cy + 26), fill="#FFFFFF")
        elif name == "Pals":               # the current pal's face
            face = pose("tansy", "idle", size=200).crop((42, 20, 158, 136))
            m = Image.new("L", face.size, 0)
            ImageDraw.Draw(m).rounded_rectangle((0, 0, 115, 115), radius=18, fill=255)
            img.paste(face, (cx - 58, cy - 58), m)
            d = ImageDraw.Draw(img)
        else:
            gear_icon(d, cx, cy, "#FFFFFF", col, s=2.1)
        ctext(d, cy + 58 + 8, name, font(22), C_CREAM, cx=cx)
    return round_screen(img)


def pals(name="flurry", current=False) -> Image.Image:
    """Apps, then Pals: one pal per page, full size, 300 px apart; swipe for
    the next. A green check on the chosen pal, Choose on the others."""
    order = [n for n, _ in CHARACTERS]
    i = order.index(name)
    img = Image.new("RGB", (466, 466), "#000000")
    for k, dx in ((-1, -300), (1, 300), (0, 0)):
        p = pose(order[(i + k) % 3], "idle", size=290)
        if k:
            p = Image.blend(p, Image.new("RGB", p.size, "#000000"), 0.5)
        img.paste(p, (233 + dx - 145, 226 - 145))
    d = ImageDraw.Draw(img)
    ctext(d, 54 - 18, name.capitalize(), font(28), C_CREAM)
    for j in range(3):
        x = 233 + (j - 1) * 20
        d.ellipse((x - 4.5, 389 - 4.5, x + 4.5, 389 + 4.5), fill=C_CREAM if j == i else "#4A4642")
    if current:
        d.ellipse((345 - 20, 108 - 20, 345 + 20, 108 + 20), fill=GREEN)
        d.line(((334, 108), (342, 116), (357, 100)), fill="#0E2A17", width=5)
    else:
        d.rounded_rectangle((233 - 75, 428 - 22, 233 + 75, 428 + 22), radius=22, fill=GREEN)
        ctext(d, 428 - 14, "Choose", font(22), "#0E2A17")
    return round_screen(img)


def settings() -> Image.Image:
    """Settings: a status screen. Read-only for now."""
    img = Image.new("RGB", (466, 466), "#000000")
    d = ImageDraw.Draw(img)
    ctext(d, 46, "Settings", font(28), "#FFFFFF")
    lab, val = font(19), font(22)
    rows = [("Battery", "84%"), ("Wi-Fi", "Connected"), ("Mac", "Online"),
            ("Waiting to sync", "3 files"), ("Recording", "On")]
    y = 112
    for i, (k, v) in enumerate(rows):
        d.text((70, y + 3), k, font=lab, fill=C_MUTED)
        w = d.textlength(v, font=val)
        d.text((396 - w, y), v, font=val, fill=GREEN if k == "Recording" else "#FFFFFF")
        if i < len(rows) - 1:
            d.line((70, y + 42, 396, y + 42), fill="#2E2A27", width=2)
        y += 56
    ctext(d, 398, "Charging", font(16), "#7E766D")
    d.rounded_rectangle((185, 436, 281, 442), radius=3, fill="#FFFFFF")   # home bar: swipe up to close
    return round_screen(img)


def device(screen: Image.Image, mark: str = "boot") -> Image.Image:
    """The keychain itself, with the button to press circled in green."""
    W = 720
    img = Image.new("RGB", (W, 560), "#1F1B18")
    d = ImageDraw.Draw(img)
    cx, cy, R = 280, 300, 236
    d.ellipse((cx - 22, 26, cx + 22, 70), outline="#8C857D", width=8)            # key ring
    d.rounded_rectangle((cx + R - 8, cy - 92, cx + R + 18, cy - 30), radius=8, fill="#6E6862")   # BOOT
    d.rounded_rectangle((cx + R - 8, cy + 30, cx + R + 18, cy + 92), radius=8, fill="#6E6862")   # PWR
    d.ellipse((cx - R, cy - R, cx + R, cy + R), fill="#2B2724", outline="#3D3833", width=4)
    s = screen.resize((410, 410), Image.LANCZOS)
    m = Image.new("L", s.size, 0)
    ImageDraw.Draw(m).ellipse((0, 0, 409, 409), fill=255)
    img.paste(s, (cx - 205, cy - 205), m)
    by = cy - 61 if mark == "boot" else cy + 61
    d.ellipse((cx + R - 36, by - 46, cx + R + 46, by + 46), outline=GREEN, width=6)
    f = font(22)
    d.text((cx + R + 54, by - 14), "Hold BOOT" if mark == "boot" else "Press PWR", font=f, fill=GREEN)
    other = "PWR" if mark == "boot" else "BOOT"
    d.text((cx + R + 30, (cy + 61 if mark == "boot" else cy - 61) - 12), other, font=font(18), fill="#8C857D")
    return img


CHAT = [("What's the weather tomorrow?", "Rain after 3, so grab the umbrella."),
        ("Add oat milk to my list", "Done, oat milk is on your shopping list.")]
MOCKS = {
    "home": lambda: home(),
    "talk": lambda: home("listening", voice=True),
    "talk-wait": lambda: home("thinking", heard="Add oat milk to my list"),
    "chat": lambda: chat(CHAT),
    "walkie": lambda: device(home("listening", voice=True)),
    "pwr": lambda: device(home(aon=True), mark="pwr"),
    "recording": lambda: home(aon=True),
    "apps": lambda: apps(),
    "pals": lambda: pals("flurry"),
    "settings": settings,
    "dizzy": lambda: home("dizzy"),
    "fall": lambda: home("fall"),
}


# ------------------------------------------------------------ gesture diagrams (SVG)

def svg(body: str) -> str:
    return ('<svg viewBox="0 0 160 160" width="140" height="140" aria-hidden="true"><defs><marker id="ah" '
            'markerWidth="8" markerHeight="8" refX="4" refY="4" orient="auto"><path d="M0,0 L8,4 L0,8 z" '
            'fill="#f08a3c"/></marker></defs><circle cx="76" cy="80" r="60" fill="#000" stroke="#5c5650" '
            'stroke-width="6"/>' + body + '</svg>')


BTNS = '<rect x="134" y="52" width="10" height="20" rx="3" fill="#5c5650"/><rect x="134" y="90" width="10" height="20" rx="3" fill="#5c5650"/>'
FINGER = '<circle cx="{x}" cy="{y}" r="10" fill="#f3ede4" opacity=".9"/>'
TAP = '<circle cx="76" cy="80" r="18" fill="none" stroke="#f08a3c" stroke-width="3"/><circle cx="76" cy="80" r="28" fill="none" stroke="#f08a3c" stroke-width="2" opacity=".5"/>'
G = {
    "swipe-down": svg(BTNS + FINGER.format(x=76, y=50) + '<line x1="76" y1="62" x2="76" y2="112" stroke="#f08a3c" stroke-width="5" stroke-linecap="round" marker-end="url(#ah)"/>'),
    "swipe-up": svg(BTNS + FINGER.format(x=76, y=112) + '<line x1="76" y1="100" x2="76" y2="50" stroke="#f08a3c" stroke-width="5" stroke-linecap="round" marker-end="url(#ah)"/>'),
    "tap": svg(BTNS + TAP + FINGER.format(x=76, y=80)),
    "double-tap": svg(BTNS + TAP + '<text x="76" y="86" font-size="18" fill="#f3ede4" text-anchor="middle">x2</text>'),
    "pick-up": svg(BTNS + '<path d="M30 130 Q 20 70 60 40" fill="none" stroke="#f08a3c" stroke-width="5" marker-end="url(#ah)"/>'),
    "shake": svg(BTNS + '<path d="M8 60 l8 0 M4 80 l12 0 M8 100 l8 0 M136 60 l8 0 M136 80 l12 0 M136 100 l8 0" stroke="#f08a3c" stroke-width="4" stroke-linecap="round"/>'),
    "shake-hard": svg(BTNS + '<path d="M4 50 l14 0 M0 80 l18 0 M4 110 l14 0 M134 50 l14 0 M134 80 l18 0 M134 110 l14 0" stroke="#ff5a4e" stroke-width="5" stroke-linecap="round"/>'),
    "boot-tap": svg('<rect x="134" y="52" width="10" height="20" rx="3" fill="#34d36b"/><rect x="134" y="90" width="10" height="20" rx="3" fill="#5c5650"/><text x="76" y="86" font-size="18" fill="#f3ede4" text-anchor="middle">tap</text>'),
}


# ------------------------------------------------------------ the guide's content

def section_rows():
    """(gesture key, label, [mock keys], text) rows for the gestures section.
    Only the first row needs a picture; the others may have none."""
    return [
        ("swipe-up", "Swipe up", ["apps"],
         "From anywhere on home. The Apps page follows your finger in: Chat, Pals, Recording, Settings and Light/Dark. Pull it down from anywhere (the grabber pill at the top shows where) to close it."),
        ("swipe-down", "Swipe down", ["chat"],
         "From anywhere on home, the middle too. The chat slides down over the pal, on your latest exchange. Drag to scroll back through older ones. Your last 20 exchanges are kept on the card, so they are still there after a restart."),
        ("swipe-up", "Swipe up in the chat", ["home"],
         "At the newest message, or drag up from the grabber at the bottom, to close the chat. It also closes by itself after about 20 quiet seconds."),
        ("tap", "Tap the screen", [], "Wakes it."),
        ("double-tap", "Double-tap the case", [], "Also wakes it, even with the screen off or asleep on battery."),
        ("pick-up", "Pick it up", [], "Lift it and turn it toward you, like a watch. Also wakes it from deep sleep."),
        ("shake", "Shake it", ["dizzy"], "Keep shaking for about 2.5 seconds and the pal gets dizzy."),
        ("shake-hard", "Keep shaking", ["fall"], "About 4 seconds of shaking and it falls over, lies there a beat, then gets back up."),
    ]


MD_HEAD = """# Puffs: what it does

A plain-language guide in two parts: Software (what the keychain and your Mac
do, and how to use them) and Hardware (the parts, flashing, and how it talks
to Claude).
[guide.html](guide.html) is the same guide with every critter pose animated;
the pictures here live in [guide-images/](guide-images/). For flashing, see
[FLASHING.md](FLASHING.md); for build milestones, [MILESTONES.md](MILESTONES.md).

This file, guide.html and the repo's README are built by
`python3 tools/build_guide.py`. Edit the text there
and rebuild whenever a feature changes.
"""


README_HEAD = """# Puffs: a privacy-first pocket pal

**[See the illustrated guide, with every critter animated](https://trainundrwater.github.io/puffs-keychain/)**

"""

README_TAIL = """
## Credits / licences

* **Inter** (titles, labels, buttons, chat bubbles and timestamps, the
  status-bar clock and the Recording word): Inter v4.1 by Rasmus Andersson
  ([rsms/inter](https://github.com/rsms/inter), official release), under
  the SIL Open Font License 1.1. Converted to LVGL fonts with lv_font_conv
  1.5.3 as `firmware/main/inter_*.c` (Bold 28, SemiBold 16/20/22/26/36,
  Regular 22 for chat bubbles, and Black 24 for the Recording word).
* **Montserrat** (icons, a fallback for symbols Inter lacks, the "One sec…"
  bubble, LVGL's built-in sizes
  and the guide's pictures): SIL Open Font License 1.1.
* **Board support:** pin map and board package from Waveshare (Apache-2.0);
  XPowersLib by Lewis He (MIT).

Puffs itself is MIT licensed (see [LICENSE](LICENSE)). The fonts keep their
own licence.
"""

REPO = "https://github.com/TrainUndrwater/puffs-keychain"

# The parts list. Plain product links only: no order numbers, referral tags or tracking.
# (part, what it's for, link or None, price in USD before tax)
PARTS = [
    ("Waveshare ESP32-S3-Touch-AMOLED-1.75-B, with case",
     "The whole device: round touchscreen, two mics, speaker, microSD slot, motion sensor, battery charger",
     "https://www.amazon.com/dp/B0F7XTJ7JW", 53.05),
    ("EEMB 3.7 V 320 mAh LiPo (LP402535), MX1.25 2-pin plug",
     "The battery", "https://www.amazon.com/dp/B08215N9R8", 9.94),
    ("SanDisk Ultra 32 GB microSDHC",
     "Storage for recordings", "https://www.amazon.com/dp/B00M55C0NS", 21.77),
]


def parts_table():
    rows = ["| Part | What it's for | Link | Price |", "|---|---|---|---|"]
    total = 0.0
    for name, what, link, price in PARTS:
        total += price or 0
        rows.append(f"| {name} | {what} | {f'[Amazon]({link})' if link else 'Link coming'} | "
                    f"{f'${price:.2f}' if price else 'About $8'} |")
    approx = "about " if any(p is None for *_, p in PARTS) else ""
    if approx:
        total += 8
    rows.append(f"| **Total** | | | **{approx}${total:.2f}** |")
    return "\n".join(rows) + "\n"




HARDWARE = """
# Hardware: building your own

## Parts list

Three parts, no soldering and no 3D printing. You also need a USB-C cable
that carries data, not just charge.

{PARTS}
Prices are what we paid in December 2026, tax included.

## Putting it together

* **Battery:**
  * The board has two small 2-pin sockets that look alike: one for the
    battery, one for the speaker. Check the labels printed beside them.
  * Before plugging it in, check that the red wire lines up with the `+`
    mark. A reversed battery can destroy the charger chip.
* **Speaker:** It comes in the box. Plug it into the other socket.
* **microSD card:** 32 GB or smaller, formatted FAT32. Bigger cards come as
  exFAT, which the firmware can't read.
* **Case:** The board ships in its case. Don't pry it out.

## Flashing the firmware

The firmware is built up in steps called milestones. Each one adds a
feature, so you can check the hardware a piece at a time. The full
walk-through is in [FLASHING.md]({REPO}/blob/main/docs/FLASHING.md).

* **Once, on your Mac:** Install Espressif's ESP-IDF 5.5 tools (about 30
  minutes).
* **Day one:** `./flash.sh 0` runs a self-test of the screen, touch, mics,
  speaker, card and sensors.
* **Your private settings:** Your Wi-Fi name and password, and your Mac's
  address, go in `firmware/config/secrets.cfg`.
  * Git ignores that file, so it never ends up on GitHub.
* **Then each milestone in turn:**

| Run | It adds |
|---|---|
| `./flash.sh 1` | The critter on screen |
| `./flash.sh 2` | Notes recorded to the card |
| `./flash.sh 3` | Always-on voice capture |
| `./flash.sh 4` | Wi-Fi sync to your Mac |
| `./flash.sh 5` | Talking to Claude |
| `./flash.sh 6` | The "Hey Muse" wake word |

```bash
. ~/esp/esp-idf/export.sh     # after the one-time setup
cd firmware
./flash.sh 0                  # day-one self-test
```

### What's in the repo

| Folder | What's in it |
|---|---|
| `firmware/` | The keychain's firmware |
| `companion/` | The Mac side: collects and transcribes recordings, and the bridge to Claude |
| `avatar/` | The critters' sprite sheets and the page that draws them |
| `docs/` | This guide, the flashing walk-through and design notes |

## How it talks to Claude

**Keychain** → home Wi-Fi → **your Mac** (speech becomes text) → **Claude**
(text only) → **your Mac** (text becomes a voice) → **keychain speaker**

* **The keychain:** Records your voice and sends the audio to your Mac over
  your home Wi-Fi. It never talks to the internet itself.
* **Your Mac:** A small program, `puffs_bridge.py`, turns the audio into
  text with whisper.cpp, on the Mac.
* **Claude:** The bridge sends just that text to Anthropic's Claude API,
  with the last 15 minutes of chat so follow-ups make sense.
  * Your Claude sign-in or API key lives on the Mac, never on the keychain.
  * Each question costs a fraction of a cent.
* **Claude's helpers:** When it needs your notes, lists, calendar or an
  email draft, Claude asks the bridge, and the bridge does it on your Mac
  and hands back only the result. Web searches run at Anthropic.
* **Back to you:** A built-in macOS voice reads the answer, and the bridge
  streams it to the keychain's speaker a sentence at a time while the text
  types itself out on screen.
* **Notes take the slow road:** They wait on the card until the keychain is
  plugged in. Then the Mac collects them, transcribes them, asks Claude for
  a summary and writes Markdown into your vault.
"""

def build():
    IMGDIR.mkdir(exist_ok=True)
    for old in IMGDIR.glob("*"):
        old.unlink()
    data = {}

    def keep(key, img, fmt="PNG", **kw):
        ext = {"PNG": "png", "WEBP": "webp", "JPEG": "jpg"}[fmt]
        img.save(IMGDIR / f"{key}.{ext}", fmt, **kw)
        b = io.BytesIO()
        img.save(b, fmt, **kw)
        data[key] = f"data:image/{'jpeg' if fmt == 'JPEG' else ext};base64," + base64.b64encode(b.getvalue()).decode()
        return f"guide-images/{key}.{ext}"

    md_img = {}
    for key, make in MOCKS.items():
        img = make()
        img = img.resize((img.width * 260 // 466, img.height * 260 // 466), Image.LANCZOS)
        md_img[key] = keep(key, img, "JPEG", quality=85)
        full = make()
        full.save(Path("/tmp") / f"guide-{key}.png")   # full size, for review
        big = full.resize((full.width * 480 // 466, full.height * 480 // 466), Image.LANCZOS)
        buf = io.BytesIO()
        big.save(buf, "JPEG", quality=84)              # the web page gets sharper pictures
        data[key] = "data:image/jpeg;base64," + base64.b64encode(buf.getvalue()).decode()
    for name, _ in CHARACTERS:
        sheet = Image.open(ROOT / "avatar" / "sheets" / f"{name}.png")
        cell = sheet_cell(sheet)
        n = sheet.width // cell
        for row, state in enumerate(STATES[:sheet.height // cell]):
            fr = [sheet.crop((i * cell, row * cell, (i + 1) * cell, (row + 1) * cell)).convert("RGB").resize((150, 150), Image.LANCZOS)
                  for i in range(n)]
            md_img[f"{name}-{state}"] = keep(f"{name}-{state}", fr[0], "WEBP", save_all=True, append_images=fr[1:],
                                              duration=2600 // n, loop=0, quality=60, method=6)
        s8 = ROOT / "avatar" / "sheets" / f"{name}-sleep8.png"
        if s8.exists():
            im = Image.open(s8).convert("RGB")
            md_img[f"{name}-sleep8"] = keep(f"{name}-sleep8", im.crop((0, 0, im.height, im.height)), "PNG", optimize=True)

    POSES = [("idle", "Idle", "Nothing's happening. It breathes and blinks."),
             ("listening", "Listening", "You're asking something (holding BOOT, or after \"Hey Muse\")."),
             ("thinking", "Thinking", "Waiting for Claude, or syncing with the Mac."),
             ("saved", "Saved", "A note or list item was saved: a hop and a check."),
             ("working", "Working", "Claude is using a tool, or a job is running on your Mac."),
             ("weather", "Weather", "It's raining outside: out comes the umbrella."),
             ("notes", "Notes", "The notetaker is recording."),
             ("confirm", "Confirm", "A yes/no card before anything leaves your machines (not used yet)."),
             ("sleep", "Sleep", "Dozing after 2 idle minutes."),
             ("dizzy", "Dizzy", "You shook it."),
             ("fall", "Fall", "You shook it hard. It gets back up."),
             ("wake", "Wake", "Just woke up: the z's fade, it shakes its head and waves.")]
    POSES = [p for p in POSES if f"tansy-{p[0]}" in md_img]   # wake shows once the sheets have it

    # ---------- Markdown
    md = [MD_HEAD, """## The idea

Puffs is a DIY, always-listening AI keychain, similar to Meta's Muse, where
**everything stays yours**. A fuzzy critter lives on its round screen. The
keychain records to its own microSD card. Your Mac collects the audio over
your home Wi-Fi, transcribes it locally with whisper.cpp, and writes
Markdown (straight into Obsidian if you like). No cloud for your audio. Only
text goes to Claude: the questions you ask, and your notes so Claude can
summarize them.

# Software: using your pal

What the keychain and your Mac do, and how to use them.

## Ways to talk to your pal

Puffs is talk-only for now, like Muse: hold a button to ask, and let
Recording catch everything else.

### 1. Walkie-talkie
"""]
    md.append(f"![Hold BOOT and talk]({md_img['talk']}) ![One sec]({md_img['talk-wait']}) ![The answer types out]({md_img['chat']})\n")
    md.append("""
* **Tap the pal:** It bounces and puffy 3D hearts float up.
* **Press BOOT and talk:** Two rising notes, and the pal leans in to listen.
  * The listening signal is a thick purple arc down the top-right rim,
    with white dots that bounce with your voice. It shows only while the
    mic is open. There's no separate mic icon.
  * Your words appear in a blue bubble as you speak.
* **Stopping:** It stops on its own after a pause.
  * Press BOOT again to stop at once: what you said is sent, or the ask
    is cancelled if you said nothing.
  * Holding BOOT while you talk still works too.
* **The answer:** The pal thinks with a "One sec…" bubble, then answers out
  loud while the words appear in a white bubble.
  * The bubble shows the whole answer. A long one grows, then scrolls
    with the words.
  * With Settings > Sound & voice > "Show replies in chat", answers go to
    the chat instead.
* **Bubbles:** Every bubble (home, Chat, drafts) has an iMessage-style
  tail: yours on the right in blue, the pal's on the left.

### 2. Always-on
""")
    md.append(f"![Recording]({md_img['recording']}) ![Turn it on with PWR]({md_img['pwr']})\n")
    md.append("""
* **On and off:** Press PWR. A press that only wakes a dozing screen
  doesn't change it.
* **While it's on:** Home shows a thick green ring round the edge and a
  black slice across the bottom with **Recording** in heavy green letters. The ring
  sits on top of the slice.
  * Inside the apps the ring and slice are hidden. A green dot in the Apps
    status bar shows it's still on.
* **What it keeps:** Only stretches where people are talking, in files up to
  5 minutes long. They land in that day's Daily note.
  * A question you ask Claude isn't also written into the recording.
* **Asleep on battery:** It doesn't record.

### 3. Note-taking (off for now)

The Notetaker is still in the code but switched off while Puffs is
talk-only (`CONFIG_PUFFS_NOTETAKER`). With it on, Claude gives each note a
title, a summary, decisions and action items above the full transcript.

## Wake word

> **Milestone 6, plugged in only.** It's off in the milestone 5 build, and
> on battery it doesn't listen for the word, to save power. Hold BOOT instead.

* **Say "Hey Muse", then your question:** A short pause sends it. You get
  the same answer as the walkie-talkie.
* **Private by design:** The word is recognized on the keychain itself, so
  nothing leaves it until it hears "Hey Muse".

## Gestures

Hold it like a stopwatch: USB plug at the bottom, buttons on top. The
whole picture and touch are turned 90° by the screen controller (setting
`PUFFS_ROTATION`, 90 by default; use 270 if a board comes out upside down).

""")
    for g, label, mocks, text in section_rows():
        md.append(f"* **{label}:** {text}\n" + ("  " + " ".join(f"![{label}]({md_img[m]})" for m in mocks) + "\n" if mocks else ""))
    md.append(f"""
### How it moves

Everything you drag follows your finger one to one, like an iPhone. Let go
and it carries on at your finger's speed: a quick flick opens or closes
from a short drag, pulling past the end stretches like a rubber band, and
a soft spring settles it without a jump. The Apps page, the chat, the
panels and the Pals pages all move this way. The chat coasts after a
flick and stretches at either end, like Messages.

## Apps

### Apps page

![Apps page]({md_img['apps']})

* **Swipe up on home:** The Apps page covers the pal.
  * **Status bar:** Wi-Fi, the time (from the internet) and battery (just
    a bolt while it charges), plus a green dot while Recording is on.
  * **Tiles:** Chat, Pals and Recording on top; Settings and Light/Dark
    below. Each one squishes when you press it.
  * **Recording:** Turns always-on listening on (green tile) or off (grey).
    It starts off, and your choice is kept after a restart. The power
    button still toggles it too.
  * **Light/Dark:** Switches Apps, Pals, Settings and the chat between
    iOS-style dark and light. Home stays black (the pals are drawn on
    black). The choice is kept after a restart.
* **Close it:** A grabber pill sits at the top, above Wi-Fi. Pull down
  from anywhere.

### Pals

![Pals]({md_img['pals']})

* **Swipe left or right:** Cover Flow style: your pal big in the middle,
  the others smaller and dimmer at the sides. Drag and the next one grows
  into the middle with your finger; its name follows the one in view.
* **Choose:** Makes that pal yours, and the keychain remembers it. Your
  current pal has a green check instead.
  * A pal that isn't on the card yet says "Not on card".
  * Pals come in two sizes. Switching to a pal of the other size restarts
    the keychain once.
* **The pals:** Tansy, Moss, Pip, Flurry, Juniper, Zip and Tansy HD.
  * Moss and Pip are tall 380 px busts that sit on the bottom edge.
  * While dozing, small white z's float up from the pal's head.
* **Making a pal (the 4-row sheet):** One PNG with four rows of 380 px
  cells: idle, listening, talking and wake.
  * `tools/sprites_to_sd.py` turns it into the card files: thinking
    reuses listening, and sleep is a dimmed idle.
  * An optional `<name>-sleep8.png` beside it becomes the 8-color doze.
  * `tools/puffs_upload_pals.py` sends a pal to the keychain over Wi-Fi.
* **Close it:** Swipe up from the bottom.

### Settings

![Settings]({md_img['settings']})

* **A list, iPhone style:** Display, Sound & voice, Watching and Device,
  each a page of rows with switches.
* **Device:** Always on, Charge to 100%, and the status rows (Wi-Fi,
  battery, Mac and card), updated every second while it's open.
* **Charge to 100%:** Off by default.
  * Off: charging stops near 90% (4.1 V), which is kinder to the battery.
  * On: it fills to 4.2 V.

### Watching and drafts

* **Watching:** Puffs keeps an eye on your inbox for things waiting on
  you. An orange badge at the top of home shows how many.
  * Tap the badge for a card. Answer Yes (green) or No (red) by tapping,
    or press BOOT and say it.
* **Drafts only, never sent:** A yes makes a draft reply. Puffs never
  sends mail.
  * Three bouncing dots show while the first draft is written.
* **Talking about a draft:** Tap Change (or press BOOT). It's a
  conversation, styled like Chat:
  * The draft dims behind the bubbles.
  * A pulsing purple mic at the bottom shows the mic is open.
  * Your words appear live in a blue bubble.
  * Puffs answers in a grey bubble and says it aloud. Then the mic opens
    again.
  * Ask for a change and the draft updates. Ask a question ("what's an
    F5?") and Puffs just answers it.
* **Buttons:** One style everywhere. No is red; Yes and Looks good are
  green. Every button bounces when you tap it.
* **Close it:** Swipe up from the bar at the bottom.

## Buttons and gestures

| Do this | It does |
|---|---|
| Press BOOT and talk | **Ask Claude.** A pause sends it |
| Press BOOT while it listens | Stop: sends what you said, or cancels |
| Press PWR | **Recording** (always-on) on or off |
| Hold PWR several seconds | Power off |
| Tap the screen, double-tap the case, or pick it up | Wakes it |
| Swipe up | **Apps:** Chat, Pals, Recording, Settings and Light/Dark |
| Pull down on Apps | Closes it |
| Swipe down | **Chat:** your latest exchange, drag for older ones |
| Swipe up in the chat | Closes it |
| Swipe left or right on Pals | The next pal |
| Swipe up from the bottom of Pals or Settings | Back home |
| Say "Hey Muse", then talk | **Wake word:** ask Claude (milestone 6, plugged in) |

## The critters and their poses

Pick one on the Pals page: **Tansy** the fox, **Flurry** the snowman or
**Juniper** the reindeer. All three have the same cartoon poses.

| Pose | | When you see it |
|---|---|---|
""")
    for st, label, text in POSES:
        md.append(f"| {label} | ![{label}]({md_img['tansy-' + st]}) | {text} |\n")
    if "tansy-sleep8" in md_img:
        md.append(f"\n![8-color doze]({md_img['tansy-sleep8']})\n\nDozing in 8 colors saves power, with the critter as a dithered picture. It's off by default for now (`CONFIG_PUFFS_DOZE_8_COLOR`).\n")
    md.append("""
## Power and sleep

* **Battery care:** The board has its own charger chip (an AXP2101).
  Plug in USB-C and it charges the battery for you.
  * It charges gently at 200 mA and stops near 90% unless Settings >
    Device > Charge to 100% is on.
  * The chip slows charging itself if it gets hot.
  * Below 3.3 V on battery, Puffs saves what it's doing and turns off
    cleanly.
  * Before you plug a battery in, check that its red wire lines up with
    the + mark on the board's connector. Some cells come wired the other
    way round.

* **Plugged in:**
  * Never sleeps deeply.
  * Dozes after 1 minute (dimmed).
  * Screen off after 10 more minutes.
* **On battery:**
  * Dozes after 1 minute.
  * Deep sleep after 1 more minute: almost no power.
* **Waking up:**
  * BOOT, a screen tap or picking it up wakes it in a second or two.
  * Each time it wakes, the z's fade, it shakes its head and waves at you.
  * Every 5 minutes it checks for a quarter second whether it's been
    plugged in.
  * Motion is watched by the motion chip itself, not the main processor.

## On your Mac

Two small Python programs in `companion/`, run from their own virtual
environment. Sign in to Claude once with `ant auth login` (or set
`ANTHROPIC_API_KEY`).

```bash
cd companion
python3 -m venv .venv && .venv/bin/pip install --require-hashes -r requirements.txt
ant auth login
.venv/bin/python puffs_bridge.py     # leave it running
.venv/bin/python puffs_sync.py       # collects recordings while it's plugged in
```

* **puffs_sync.py:** Collects recordings over Wi-Fi when the keychain is
  plugged in, transcribes them with whisper.cpp, and writes Markdown.
  * It copies the audio over even before whisper.cpp is set up; the
    keychain keeps its copy until it's transcribed.
* **puffs_bridge.py:** Answers quick asks.
  * Captions, transcript and Claude.
  * The weather (Apple Weather via a Shortcut called "Puffs Weather") and
    today's suggestion (`Today.md` in the vault).
  * Mac jobs started with `puffs_bridge.py run -- <command>`, which show the
    working pose and ping when done.
  * Each time the keychain checks in, the bridge notes its address in
    `~/.config/puffs/board_ip`.

### Tools

In `tools/`, run with `python3`:

* **puffs_upload_pals.py:** Sends new pal animations over Wi-Fi, so the
  card can stay in the keychain.
  * Files go to `puffs/sprites/<pal>.new` and swap in once they've all
    arrived. The old set is kept as `<pal>.old-N`; nothing is deleted.
* **puffs_wifi_test.py:** Status, the file list, and a copy of one
  recording. It never deletes anything or prints secrets.
* **set_sync_token.py:** Writes one random sync token to both the firmware
  settings and the Mac config.
* **Finding the keychain:** The tools try `puffs.local` first, then the
  address the bridge last saw (`board_ip`), because the router can hand
  out a new one. `--host` overrides both. Nothing is hardcoded.

### What you can ask it to do

* **Your notes:** "What did Dana say about Friday?" It searches and reads
  your vault, past conversations included.
  * "Add that to my trip notes" adds to a note, or updates it and keeps
    the rest.
* **Lists:** "Add a Lego set to the Christmas list."
* **Email drafts:** "Draft a reply to Dana saying Friday works."
  * Ask for changes and it revises the same draft, so there's only ever
    one version.
  * Drafts land in the vault, and in Gmail's or Fastmail's Drafts folder if
    you set up mail accounts. Nothing is ever sent.
  * With several accounts, say which: "from my work email".
* **Calendar:** "What's on tomorrow?" It reads Calendar.app on your Mac.
* **The web:** "When does the hardware store close?" At most two searches
  a question.
* **Your style:** Put your writing rules in `Style.md` in the vault, and
  drafts and answers follow them. Answers stay short for the small screen.

### What lands in your Puffs vault

Puffs gets its own Obsidian vault, `~/Documents/Puffs` by default (in
Obsidian: "Open folder as vault"). Every conversation, note and transcript
lands there. Change the path in `~/.config/puffs/config.json` on your Mac.

| File | What's in it |
|---|---|
| `Daily/<date>.md` | Always-on transcripts by time |
| `Conversations/<date>.md` | Every quick ask: your question and Claude's answer |
| `Log.md` | One line per thing done, and Mac jobs starting and finishing |
| `Today.md` | The suggestion shown on the keychain (you or your morning brief write it) |
| `Notes/<date time> <title>.md` | Each note, when the Notetaker is on: summary, decisions, action items, transcript |
| `Lists/<name>.md` | Your lists, as checklists |
| `Drafts/<name>.md` | Email drafts, one file per draft, updated in place |
| `Style.md` | Your writing rules, if you keep them (you write this one) |

Original audio is kept in `~/Puffs/audio`.

## Privacy

* **Speech:** Becomes text on your Mac. No cloud speech services.
* **Claude (Anthropic):** Gets text only: your questions, transcripts to
  summarize, and the bits of your notes, lists or calendar it looks up to
  answer you.
* **Wake word:** Runs on the keychain. Nothing leaves until it hears "Hey Muse".
* **Git:** No keys, Wi-Fi passwords or personal details. Secrets live in
  `firmware/config/secrets.cfg` and `~/.config/puffs/config.json` (both
  ignored), and a pre-commit check blocks leaks.

""")
    md.append(HARDWARE.replace("{PARTS}", parts_table()).replace("{REPO}", REPO))
    md.append("""
## Not done yet

* **Later:** Camera, the speaker, the yes/no card in real use, and routing
  "add to my list" into specific lists.
* **Security:** Signed requests, so the sync token never crosses Wi-Fi, are
  built but not merged. Flash encryption is still undecided.
* **On the board:** The milestone 5 talk build runs with Wi-Fi, at about
  35 to 37 frames a second with about 90 KB of fast memory free.
""")
    (DOCS / "GUIDE.md").write_text("".join(md))

    # ---------- README.md: the same guide, so the repo's front page explains it
    body = "".join(md[1:]).replace("## The idea\n\n", "", 1).replace("](guide-images/", "](docs/guide-images/")
    (ROOT / "README.md").write_text(README_HEAD + body + README_TAIL)

    # ---------- HTML (same text, pictures written into the page)
    page = md_to_html("".join(md), data)
    (DOCS / "guide.html").write_text(page)
    print(f"GUIDE.md, guide.html ({(DOCS / 'guide.html').stat().st_size / 1e6:.1f} MB), {len(data)} pictures")


# ------------------------------------------------------------ tiny Markdown -> HTML for this guide

CSS = """
/* VOICE: warm, playful gadget manual; short sentences, one idea per row
   IDEA: the keychain's own screens: round amber, cream bubbles, charcoal glass
   PICTURE: the device in the hero, then each screen beside its words
   COLOUR and TYPE: cream ground, charcoal hero, amber lead, green only for always-on; Nunito
   LAYOUT: hero, sticky menu, alternating picture/text rows, critter picker, tables */
:root{color-scheme:light dark;--bg:light-dark(#fbf6ee,#151210);--panel:light-dark(#fff,#201b17);--ink:light-dark(#2a2420,#f3ede4);--muted:light-dark(#6f655b,#b9ae9f);--amber:#f2be4a;--orange:#ee8a2a;--green:#2fb85c;--line:light-dark(#eadfce,#332b25);--code:light-dark(#f3eadc,#2a231e)}
:root[data-theme=light]{color-scheme:light}:root[data-theme=dark]{color-scheme:dark}
*{box-sizing:border-box;min-width:0}
body{margin:0;background:var(--bg);color:var(--ink);font:17px/1.6 Nunito,system-ui,sans-serif;overflow-x:clip}
html{scroll-padding-top:72px;scroll-behavior:smooth}
a{color:var(--orange)} code{background:var(--code);padding:1px 6px;border-radius:6px;font-size:.88em;overflow-wrap:anywhere}
pre{background:#1b1714;color:#f3ede4;padding:16px 18px;border-radius:14px;overflow-x:auto;font-size:14px}
.wrap{max-width:1100px;margin:0 auto;padding:0 max(4vw,16px)}
.hero{background:#1b1714;color:#f3ede4;padding:clamp(28px,5vw,64px) 0}
.hero .wrap{display:grid;grid-template-columns:minmax(0,1.05fr) minmax(0,1fr);gap:clamp(20px,4vw,56px);align-items:center}
.hero h1{font-size:clamp(38px,5vw,56px);line-height:1.04;margin:0 0 14px;font-weight:900;text-wrap:balance}
.hero h1 span{color:var(--amber)}
.hero p{color:#cfc4b5;font-size:18px;margin:0 0 12px;max-width:34em}
.hero b{color:#fff}
.pills{display:flex;flex-wrap:wrap;gap:8px;margin-top:18px}
.pills span{background:#2b2520;border:1px solid #3d352e;border-radius:999px;padding:6px 14px;font-weight:700;font-size:15px}
.hero figure{margin:0}.hero figure img{width:100%;border-radius:28px;display:block}
nav{position:sticky;top:0;z-index:5;background:color-mix(in srgb,var(--bg) 92%,transparent);backdrop-filter:blur(8px);border-bottom:1px solid var(--line)}
nav .wrap{display:flex;gap:6px;overflow-x:auto;padding-block:10px}
nav a{flex:none;color:var(--ink);text-decoration:none;font-weight:800;font-size:15px;padding:8px 14px;border-radius:999px}
nav a.part{background:var(--ink);color:var(--bg);margin-left:10px}nav a.part:first-child{margin-left:0}
.partbanner{background:#1b1714;color:#f3ede4;padding:clamp(28px,4vw,48px) 0}
.partbanner span{display:inline-block;font-weight:900;font-size:14px;letter-spacing:.12em;text-transform:uppercase;color:var(--amber)}
.partbanner h2{color:#fff;margin:6px 0 8px}.partbanner p{color:#cfc4b5;margin:0;font-size:18px}
nav a:hover,nav a:focus-visible{background:var(--panel);outline:2px solid var(--orange)}
section{padding:clamp(32px,5vw,60px) 0;border-bottom:1px solid var(--line)}
section.alt{background:var(--panel)}
h2{font-size:clamp(30px,3.6vw,40px);line-height:1.1;margin:0 0 10px;font-weight:900;text-wrap:balance}
h3{font-size:26px;margin:0 0 8px;line-height:1.15}
.lede{color:var(--muted);font-size:18px}
.row{display:grid;grid-template-columns:minmax(0,300px) minmax(0,1fr);gap:clamp(20px,4vw,48px);align-items:center;padding:26px 0;border-top:1px solid var(--line)}
.row.flip{grid-template-columns:minmax(0,1fr) minmax(0,300px)}
.row.flip .pic{order:2}
.pic{display:grid;gap:14px;justify-items:center}
.pic img{width:100%;max-width:300px;border-radius:50%;background:#000;box-shadow:0 0 0 8px #2b2520,0 18px 40px #0004;display:block}
.pic img.device{border-radius:24px;box-shadow:0 18px 40px #0004}
.pic.many{grid-template-columns:repeat(3,minmax(0,1fr))}
.row.wide{grid-template-columns:1fr}.row.wide .pic.many img{max-width:240px}
.tag{display:inline-block;font-weight:900;font-size:14px;border-radius:8px;padding:2px 10px;margin-bottom:8px;color:#1c120a;background:var(--amber)}
.tag.green{background:var(--green);color:#fff}
ul{padding-left:22px;margin:10px 0}li{margin:6px 0}li::marker{color:var(--orange)}
li b{color:var(--ink)}
.note{background:var(--panel);border:1px solid var(--line);border-left:6px solid var(--green);border-radius:14px;padding:12px 16px;margin:14px 0;font-weight:700}
.cards{display:grid;grid-template-columns:repeat(auto-fill,minmax(300px,1fr));gap:16px;margin-top:10px}
.card{background:var(--panel);border:1px solid var(--line);border-radius:20px;padding:16px;display:grid;grid-template-columns:96px minmax(0,1fr);gap:14px;align-items:center}
.card svg{width:96px;height:96px}
.card img{grid-column:1/-1;width:100%;max-width:200px;justify-self:center;border-radius:50%;background:#000}
.card h3{font-size:20px;margin:0 0 4px}.card p{margin:0;color:var(--muted);font-size:15.5px}
.tablewrap{overflow-x:auto;margin:12px 0}
table{border-collapse:separate;border-spacing:0;width:100%;background:var(--panel);border:1px solid var(--line);border-radius:16px;overflow:hidden}
th,td{text-align:left;padding:11px 16px;border-bottom:1px solid var(--line);vertical-align:top}
tr:last-child td{border-bottom:0}
th{font-size:14px;color:var(--muted);font-weight:800;background:color-mix(in srgb,var(--amber) 14%,var(--panel))}
.critters input{position:absolute;opacity:0;pointer-events:none}
.pick{display:flex;flex-wrap:wrap;gap:8px;margin:6px 0 22px}
.pick label{font-weight:800;background:var(--bg);border:2px solid var(--line);border-radius:999px;padding:9px 18px;min-height:44px;display:inline-flex;align-items:center;cursor:pointer}
#c-tansy:checked~.pick label[for=c-tansy],#c-flurry:checked~.pick label[for=c-flurry],#c-juniper:checked~.pick label[for=c-juniper]{background:var(--orange);border-color:var(--orange);color:#fff}
.critters input:focus-visible~.pick label{outline:2px dashed var(--orange)}
.poses{display:grid;grid-template-columns:repeat(auto-fill,minmax(160px,1fr));gap:18px}
.pose{margin:0;text-align:center}
.pose img{width:100%;max-width:160px;aspect-ratio:1;border-radius:50%;background:#000;display:none;margin:0 auto}
#c-tansy:checked~.poses img.tansy,#c-flurry:checked~.poses img.flurry,#c-juniper:checked~.poses img.juniper{display:block}
.pose b{display:block;font-size:18px;margin-top:6px}.pose span{color:var(--muted);font-size:15px}
.doze{display:flex;gap:20px;align-items:center;margin-top:22px}
.doze img{width:120px;border-radius:50%;image-rendering:pixelated;flex:none}
footer{padding:36px 0;color:var(--muted);font-size:15px}
@media(max-width:720px){.hero .wrap,.row,.row.flip{grid-template-columns:1fr}.row.flip .pic{order:0}.card{grid-template-columns:72px minmax(0,1fr)}.card svg{width:72px;height:72px}}
@media(max-width:600px){table{font-size:14px}}
@media(prefers-reduced-motion:reduce){html{scroll-behavior:auto}}
"""


def inline(s: str, data) -> str:
    s = html.escape(s, quote=False)
    s = re.sub(r"`([^`]+)`", r"<code>\1</code>", s)
    s = re.sub(r"\*\*([^*]+)\*\*", r"<b>\1</b>", s)
    s = re.sub(r"\[([^\]]+)\]\(([^)]+)\)", r'<a href="\2">\1</a>', s)
    return s


def slug(t: str) -> str:
    return re.sub(r"[^a-z0-9]+", "-", t.lower()).strip("-")


def bullets(items, data) -> str:
    o, depth = [], -1
    for lvl, text, _ in items:
        while depth < lvl:
            o.append("<ul>")
            depth += 1
        while depth > lvl:
            o.append("</li></ul>")
            depth -= 1
        if o and not o[-1].endswith("<ul>"):
            o.append("</li>")
        o.append(f"<li>{inline(text, data)}")
    while depth >= 0:
        o.append("</li></ul>")
        depth -= 1
    return "".join(o)


def md_to_html(md: str, data) -> str:
    """Turn the guide's Markdown into the styled page: hero, menu, one section
    per ## heading, and a picture-beside-text row per ### block."""
    def img_tag(alt, path):
        key = Path(path).stem
        cls = ' class="device"' if key in ("walkie", "pwr") else ""
        return f'<img{cls} src="{data[key]}" alt="{html.escape(alt)}">'

    lines = md.split("\n")
    # --- split into ## sections, each a list of tokens
    sections, cur = [], None
    i = 0
    while i < len(lines):
        ln = lines[i]
        if ln.startswith("# "):
            if ":" in ln and ln[2:].split(":")[0] in ("Software", "Hardware"):
                name, sub = ln[2:].split(":", 1)
                cur = {"part": name.strip(), "sub": sub.strip(), "tokens": []}
                sections.append(cur)
            i += 1
            continue
        if ln.startswith("## "):
            cur = {"title": ln[3:].strip(), "tokens": []}
            sections.append(cur)
            i += 1
            continue
        if cur is None or not ln.strip():
            i += 1
            continue
        t = cur["tokens"]
        if ln.startswith("### "):
            t.append(("h3", ln[4:].strip()))
            i += 1
        elif ln.startswith("!["):
            t.append(("imgs", re.findall(r"!\[([^\]]*)\]\(([^)]+)\)", ln)))
            i += 1
        elif ln.startswith(">"):
            body = []
            while i < len(lines) and lines[i].startswith(">"):
                body.append(lines[i].lstrip("> ").rstrip())
                i += 1
            t.append(("note", inline(" ".join(body), data)))
        elif ln.startswith("```"):
            j = i + 1
            while not lines[j].startswith("```"):
                j += 1
            t.append(("html", "<pre><code>" + html.escape("\n".join(lines[i + 1:j])) + "</code></pre>"))
            i = j + 1
        elif ln.startswith("|"):
            rows = []
            while i < len(lines) and lines[i].startswith("|"):
                rows.append([c.strip() for c in lines[i].strip("|").split("|")])
                i += 1
            t.append(("table", rows))
        elif re.match(r"\* ", ln):
            items = []
            while i < len(lines) and (re.match(r"\s*\* ", lines[i]) or (lines[i].startswith("  ") and lines[i].strip())):
                m2 = re.match(r"(\s*)\* (.*)", lines[i])
                if m2:
                    items.append([len(m2.group(1)) // 2, m2.group(2), []])
                elif lines[i].strip().startswith("!["):
                    items[-1][2] += re.findall(r"!\[([^\]]*)\]\(([^)]+)\)", lines[i])
                else:
                    items[-1][1] += " " + lines[i].strip()
                i += 1
            t.append(("list", items))
        else:
            para = [ln.strip()]
            i += 1
            while i < len(lines) and lines[i].strip() and not re.match(r"(#|\||!\[|\* |>|```)", lines[i]):
                para.append(lines[i].strip())
                i += 1
            t.append(("p", inline(" ".join(para), data)))

    def render_table(rows):
        if rows[0][0] == "Pose":
            o = ['<div class="critters">']
            for k, (n, _) in enumerate(CHARACTERS):
                o.append(f'<input type="radio" name="critter" id="c-{n}"{" checked" if k == 0 else ""} aria-label="{n}">')
            o.append('<div class="pick">' + "".join(f'<label for="c-{n}">{l}</label>' for n, l in CHARACTERS) + "</div>")
            o.append('<div class="poses">')
            for r in rows[2:]:
                st = re.search(r"tansy-(\w+)", r[1]).group(1)
                imgs = "".join(f'<img class="{n}" src="{data[n + "-" + st]}" alt="{r[0]}">' for n, _ in CHARACTERS)
                o.append(f'<figure class="pose">{imgs}<b>{r[0]}</b><span>{inline(r[2], data)}</span></figure>')
            return "".join(o) + "</div></div>"
        t = ["<div class=\"tablewrap\"><table><tr>" + "".join(f"<th>{inline(c, data)}</th>" for c in rows[0]) + "</tr>"]
        for r in rows[2:]:
            t.append("<tr>" + "".join(f"<td>{inline(c, data)}</td>" for c in r) + "</tr>")
        return "".join(t) + "</table></div>"

    def render_tokens(tokens):
        o = []
        for kind, v in tokens:
            if kind == "p":
                o.append(f"<p>{v}</p>")
            elif kind == "note":
                o.append(f'<div class="note">{v}</div>')
            elif kind == "html":
                o.append(v)
            elif kind == "table":
                o.append(render_table(v))
            elif kind == "imgs":
                if len(v) == 1 and "sleep8" in v[0][1]:
                    continue   # shown with its caption below
                o.append('<div class="pic' + (" many" if len(v) > 2 else "") + '">' + "".join(img_tag(a, p) for a, p in v) + "</div>")
            elif kind == "list":
                if v and v[0][2]:   # gesture cards
                    rows = {r[1]: r for r in section_rows()}
                    o.append('<div class="cards">')
                    for _, text, imgs in v:
                        lab = re.match(r"\*\*(.+?):\*\* (.*)", text)
                        o.append(f'<div class="card">{G[rows[lab.group(1)][0]]}<div><h3>{html.escape(lab.group(1))}</h3>'
                                 f'<p>{inline(lab.group(2), data)}</p></div>' + "".join(img_tag(a, p) for a, p in imgs) + "</div>")
                    o.append("</div>")
                else:
                    o.append(bullets(v, data))
        return "".join(o)

    TAGS = {"Walkie-talkie": "", "Note-taking": "", "Always-on": " green"}
    out, nav, flip = [], [], False
    idea = ""
    for sec in sections:
        if "part" in sec:
            pid = slug(sec["part"])
            lede = " ".join(v for k, v in sec["tokens"] if k == "p")
            nav.append(f'<a class="part" href="#{pid}">{html.escape(sec["part"])}</a>')
            out.append(f'<section id="{pid}" class="partbanner"><div class="wrap"><span>{html.escape(sec["part"])}</span>'
                       f'<h2>{html.escape(sec["sub"][0].upper() + sec["sub"][1:])}</h2>' + (f"<p>{lede}</p>" if lede else "") + "</div></section>")
            continue
        title, tokens = sec["title"], sec["tokens"]
        if title == "The critters and their poses":
            tokens = [t for t in tokens if not (t[0] == "p" and t[1].startswith("Dozing in 8 colors"))]
        if title == "The idea":
            idea = " ".join(v for k, v in tokens if k == "p")
            continue
        sid = slug(title)
        nav.append(f'<a href="#{sid}">{html.escape(title)}</a>')
        body = []
        # group into blocks: an optional ### title, then everything up to the next ###
        blocks, curb = [], {"h3": None, "tokens": []}
        for tok in tokens:
            if tok[0] == "h3":
                blocks.append(curb)
                curb = {"h3": tok[1], "tokens": []}
            else:
                curb["tokens"].append(tok)
        blocks.append(curb)
        for b in blocks:
            if not b["h3"] and not b["tokens"]:
                continue
            imgs = [t for t in b["tokens"] if t[0] == "imgs" and "sleep8" not in t[1][0][1]]
            rest = [t for t in b["tokens"] if t not in imgs]
            head = ""
            if b["h3"]:
                m = re.match(r"\d+\. (.*)", b["h3"])
                name = m.group(1) if m else b["h3"]
                head = (f'<span class="tag{TAGS[name]}">{html.escape(name)}</span>' if name in TAGS else "") + \
                       (f"<h3>{inline(name, data)}</h3>" if name not in TAGS else "")
            if imgs and len(imgs) == 1 and len(imgs[0][1]) >= 3:
                body.append(f'<div class="row wide"><div>{head}{render_tokens(rest)}</div>{render_tokens(imgs)}</div>')
            elif imgs:
                cls = "row flip" if flip else "row"
                flip = not flip
                body.append(f'<div class="{cls}">{render_tokens(imgs)}<div>{head}{render_tokens(rest)}</div></div>')
            else:
                body.append((f'<div class="sub">{head}</div>' if head else "") + render_tokens(rest))
        if title == "The critters and their poses":
            s8 = data.get("tansy-sleep8")
            if s8:
                body.append(f'<div class="doze"><img src="{s8}" alt="8-color doze"><p class="lede">Dozing in 8 colors saves power, with the critter as a dithered picture. It&#39;s off by default for now (<code>CONFIG_PUFFS_DOZE_8_COLOR</code>).</p></div>')
        alt = ' class="alt"' if title in ("The critters and their poses", "Wake word", "Apps", "Power and sleep", "Privacy", "Putting it together", "How it talks to Claude") else ""
        out.append(f'<section id="{sid}"{alt}><div class="wrap"><h2>{html.escape(title)}</h2>{"".join(body)}</div></section>')

    hero = (f'<header class="hero"><div class="wrap"><div><h1>Puffs, a pocket pal that <span>keeps everything yours</span></h1>'
            f"<p>{idea}</p>"
            '<div class="pills"><span>Round 1.75" AMOLED</span><span>Speech stays on your Mac</span><span>Markdown into Obsidian</span><span>Only text goes to Claude</span></div></div>'
            f'<figure><img src="{data["walkie"]}" alt="The keychain, with the BOOT button circled"></figure></div></header>')
    return ('<!DOCTYPE html>\n<html lang="en"><head><meta charset="utf-8">'
            '<meta name="viewport" content="width=device-width, initial-scale=1">'
            "<title>Puffs: what it does</title>"
            '<meta name="claude:search" content="A feature guide for a round-screen keychain companion with a fuzzy animated critter, '
            'similar to Meta Muse. It shows each way to talk to it, every gesture beside the screen it leads to, and every pose for three critters. '
            'Warm cream and amber pages with round screen pictures, like a friendly gadget manual.">'
            '<link rel="preconnect" href="https://fonts.googleapis.com">'
            '<link href="https://fonts.googleapis.com/css2?family=Nunito:wght@500;700;800;900&display=swap" rel="stylesheet">'
            f"<style>{CSS}</style></head><body>{hero}"
            f'<nav aria-label="Sections"><div class="wrap">{"".join(nav)}</div></nav><main>'
            + "\n".join(out) +
            '</main><footer><div class="wrap">Built by <code>tools/build_guide.py</code>, which also writes the README and docs/GUIDE.md. '
            'MIT licensed. Fonts: Inter v4.1 by Rasmus Andersson and Montserrat, both SIL Open Font License 1.1. <a href="https://github.com/TrainUndrwater/puffs-keychain">Source on GitHub</a>.</div></footer></body></html>\n')


if __name__ == "__main__":
    build()
