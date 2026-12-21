#!/usr/bin/env python3
"""Draw the manual's pictures into docs/guide-images/. docs/GUIDE.md and README.md are hand-written now; guide.html comes from build_showcase.py.

    pip3 install pillow
    python3 tools/build_guide.py

One source for every file. The screen pictures are drawn here (466 x 466, the
keychain's size) from the pal sprite sheets in avatar/sheets/ and the app
icons in firmware/main/app_icons.c (read only). guide.html has every picture
written straight into the page (no script needed, so it shows up in any
viewer), and GUIDE.md points at the same pictures saved in docs/guide-images/.
README.md is written by hand now. Run it again whenever a
feature or a sheet changes.
"""
import base64
import functools
import html
import io
import math
import re
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
DOCS = ROOT / "docs"
IMGDIR = DOCS / "guide-images"
# The sheets in avatar/sheets/ are the older 12-row kind; these are their rows.
STATES = ["idle", "listening", "thinking", "saved", "working", "weather", "notes", "confirm",
          "sleep", "dizzy", "fall", "wake"]
CHARACTERS = [("tansy", "Tansy the fox"), ("flurry", "Flurry the snowman"), ("juniper", "Juniper the reindeer")]
FONT = ROOT / "tools" / "fonts" / "Montserrat-Bold.ttf"   # stands in for every face (the keychain uses Inter)
C_PAL_INK, C_MUTED, C_CREAM = "#2A2724", "#BDB3A6", "#F3EDE4"
GREEN = "#30D158"        # Yes and Looks good (watch.c COL_YES)
RED = "#FF453A"          # No (watch.c COL_NO)
ORANGE = "#FF9F0A"       # the Watching badge on home (watch.c COL_ORANGE)
VOICE = "#C98BE6"        # the listening arc (sprites.h SPRITES_VOICE_RGB)
MIC_PURPLE = "#AF52DE"   # the pulsing mic in a draft conversation (watch.c COL_PURPLE)
YOU_BLUE = "#0A84FF"     # your bubbles (nav.c, avatar.c COL_YOU)
PAL_GREY = "#262628"     # Puffs' bubbles in Chat
TIME_GREY = "#8E8E93"    # timestamps, typing dots, subtitles


# ------------------------------------------------------------ drawing helpers

def font(px):
    return ImageFont.truetype(str(FONT), px)


@functools.lru_cache(maxsize=None)
def sheet(name: str) -> Image.Image:
    return Image.open(ROOT / "avatar" / "sheets" / f"{name}.png").convert("RGB")


def sheet_cell(sh) -> int:
    """Frame size: these sheets have 12 rows (with the one-shot wake) or 11."""
    w, h = sh.size
    return next((h // r for r in (12, 11) if h % r == 0 and w % (h // r) == 0), h // 11)


def pose(name: str, state: str, frame: int = 4, size: int = 320) -> Image.Image:
    sh = sheet(name)
    cell = sheet_cell(sh)
    row = STATES.index(state)
    return sh.crop((frame * cell, row * cell, (frame + 1) * cell, (row + 1) * cell)).resize((size, size), Image.LANCZOS)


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


def bubble(d, text, fill, ink, you, bottom, cx=233, x0=None, maxw=320, f=None):
    """An iMessage-style bubble with its tail at the bottom corner: yours on
    the right, Puffs' on the left. Returns its top edge."""
    f = f or font(21)
    lines = wrap(d, text, f, maxw - 32)
    h = len(lines) * 28 + 20
    w = max(d.textlength(l, font=f) for l in lines) + 32
    x = x0 if x0 is not None else cx - w / 2
    y = bottom - h
    d.rounded_rectangle((x, y, x + w, bottom), radius=min(h / 2, 22), fill=fill)
    tx = x + w - 4 if you else x + 4
    d.polygon([(tx, bottom - 18), (tx + (14 if you else -14), bottom), (tx - (10 if you else -10), bottom - 2)], fill=fill)
    for i, l in enumerate(lines):
        d.text((x + 16, y + 9 + i * 28), l, font=f, fill=ink)
    return y


def voice_arc(img, level=0.8):
    """Listening: a thick purple band on the top-right rim (22 to 72 degrees,
    round ends) with seven white dots bouncing with your voice. No mic badge:
    the arc alone says the mic is open (sprites.c voice_draw)."""
    cx = cy = 233
    R, band = 233 - 5, 54
    ri, rm = R - band, R - band / 2
    a0, a1 = 22, 72
    m = Image.new("L", img.size, 0)
    md = ImageDraw.Draw(m)
    md.pieslice((cx - R, cy - R, cx + R, cy + R), -a1, -a0, fill=255)
    md.ellipse((cx - ri, cy - ri, cx + ri, cy + ri), fill=0)
    for a in (a0, a1):                    # round ends
        x, y = cx + rm * math.cos(math.radians(a)), cy - rm * math.sin(math.radians(a))
        md.ellipse((x - band / 2, y - band / 2, x + band / 2, y + band / 2), fill=255)
    img.paste(Image.new("RGB", img.size, VOICE), (0, 0), m)
    d = ImageDraw.Draw(img)
    r = 5
    maxhl = band / 2 - r - 2
    for i, w in enumerate((0.7, 0.85, 0.95, 1.0, 0.9, 0.8, 0.7)):
        a = math.radians(a1 - (a1 - a0) * (i + 1) / 8)
        hl = 1 + level * w * maxhl * (0.6 + 0.4 * math.sin(i * 1.7) ** 2)
        lo, hi = max(rm - hl, ri + r + 2), min(rm + hl, R - r - 2)
        p0 = (cx + lo * math.cos(a), cy - lo * math.sin(a))
        p1 = (cx + hi * math.cos(a), cy - hi * math.sin(a))
        d.line((p0, p1), fill="#FFFFFF", width=r * 2)
        for x, y in (p0, p1):
            d.ellipse((x - r, y - r, x + r, y + r), fill="#FFFFFF")


def badge(d, n=2):
    """The orange Watching badge at the top of home (watch.c build_badge)."""
    d.ellipse((233 - 27, 37 - 27, 233 + 27, 37 + 27), fill=ORANGE)
    ctext(d, 37 - 17, str(n), font(28), "#FFFFFF")


def one_sec(d):
    """While Puffs thinks: a cream 'One sec...' bubble by the pal's head (avatar.c build_talk)."""
    f = font(22)
    t = "One sec…"
    w, h = d.textlength(t, font=f) + 44, 50
    x, y = 233 + 78 - w / 2, 233 - 150 - h / 2
    d.rounded_rectangle((x, y, x + w, y + h), radius=25, fill=C_CREAM)
    d.polygon([(x + 4, y + h - 18), (x - 10, y + h), (x + 14, y + h - 2)], fill=C_CREAM)
    d.text((x + 22, y + 12), t, font=f, fill=C_PAL_INK)


def heart(d, cx, cy, s, col="#FF5C8A"):
    d.ellipse((cx - s, cy - s * 0.9, cx, cy + s * 0.1), fill=col)
    d.ellipse((cx, cy - s * 0.9, cx + s, cy + s * 0.1), fill=col)
    d.polygon([(cx - s * 0.97, cy - s * 0.25), (cx + s * 0.97, cy - s * 0.25), (cx, cy + s * 0.95)], fill=col)
    d.ellipse((cx - s * 0.62, cy - s * 0.62, cx - s * 0.32, cy - s * 0.38), fill="#FFC2D4")


def home(state="idle", name="tansy", listening=False, thinking=False, heard="", say="",
         count=2, hearts=False) -> Image.Image:
    img = Image.new("RGB", (466, 466), "#000000")
    img.paste(pose(name, state), (73, 73))
    if listening:
        voice_arc(img)
    d = ImageDraw.Draw(img)
    if count:
        badge(d, count)
    if thinking:
        one_sec(d)
    if heard:
        bubble(d, heard, YOU_BLUE, "#FFFFFF", True, 408)
    if say:
        bubble(d, say, "#FFFFFF", "#000000", False, 408)
    if hearts:
        for x, y, s in ((205, 150, 26), (262, 112, 20), (300, 168, 16), (178, 96, 14)):
            heart(d, x, y, s)
    return round_screen(img)


def chat(pairs) -> Image.Image:
    """Chat, like Messages: black, your bubbles blue on the right, Puffs' dark
    grey on the left, one grey timestamp, a grabber at the bottom."""
    img = Image.new("RGB", (466, 466), "#000000")
    d = ImageDraw.Draw(img)
    blocks = []
    for you, pal in pairs:
        blocks.append((you, True))
        if pal is not None:
            blocks.append((pal, False))
    y = 388
    f = font(21)
    for text, you in reversed(blocks):
        lines = wrap(d, text, f, 300 - 32)
        w = max(d.textlength(l, font=f) for l in lines) + 32
        x0 = 404 - w if you else 56
        top = bubble(d, text, YOU_BLUE if you else PAL_GREY, "#FFFFFF", you, y, x0=x0, maxw=300, f=f)
        y = top - 10
    ctext(d, y - 28, "Today 9:41 AM", font(16), TIME_GREY)
    fade = Image.linear_gradient("L").resize((466, 90)).transpose(Image.FLIP_TOP_BOTTOM)
    img.paste(Image.new("RGB", (466, 90), "#000000"), (0, 0), fade)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((173, 430, 293, 436), radius=3, fill="#9A9A9A")
    return round_screen(img)


@functools.lru_cache(maxsize=None)
def app_icon(key: str) -> Image.Image:
    """One drawer icon, read from firmware/main/app_icons.c (100 x 100 RGB565
    then 8-bit alpha). Read only: the firmware is never changed here."""
    src = (ROOT / "firmware" / "main" / "app_icons.c").read_text()
    m = re.search(r"icon_%s_px\[\] = \{(.*?)\};" % key, src, re.S)
    b = bytes(int(x) for x in re.findall(r"\d+", m.group(1)))
    n = 100 * 100
    rgb = Image.new("RGB", (100, 100))
    px = []
    for i in range(n):
        v = b[2 * i] | b[2 * i + 1] << 8
        px.append((((v >> 11) & 31) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31))
    rgb.putdata(px)
    rgb.putalpha(Image.frombytes("L", (100, 100), b[2 * n:3 * n]))
    return rgb


def apps(count=2) -> Image.Image:
    """Swipe up on home: the drawer, four icons in a 2 x 2 grid (nav.c build_apps)."""
    img = Image.new("RGB", (466, 466), "#000000")
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((173, 23, 293, 29), radius=3, fill="#A8A8AD")     # grabber: pull down to close
    for key, name, cx, cy in (("chat", "Chat", 160, 154), ("pals", "Pals", 306, 154),
                              ("settings", "Settings", 160, 305), ("watch", "Watching", 306, 305)):
        ic = app_icon(key)
        img.paste(ic, (cx - 50, cy - 50), ic)
        d = ImageDraw.Draw(img)
        ctext(d, cy + 60, name, font(16), "#F2F2F2", cx=cx)
        if key == "watch" and count:
            bx, by = cx + 50, cy - 50
            d.ellipse((bx - 15, by - 15, bx + 15, by + 15), fill="#FF3B30")
            ctext(d, by - 10, str(count), font(16), "#FFFFFF", cx=bx)
    return round_screen(img)


def pals(name="flurry", current=False) -> Image.Image:
    """Pals: Cover Flow. The pal in view big in the middle, its neighbours small
    and dim at the sides; Choose underneath (a green check on your pal)."""
    order = [n for n, _ in CHARACTERS]
    i = order.index(name)
    img = Image.new("RGB", (466, 466), "#000000")
    for k, dx in ((-1, -170), (1, 170), (0, 0)):
        p = pose(order[(i + k) % 3], "idle", size=300 if k == 0 else 150)
        if k:
            p = Image.blend(p, Image.new("RGB", p.size, "#000000"), 0.5)
        img.paste(p, (233 + dx - p.width // 2, 222 - p.height // 2))
    d = ImageDraw.Draw(img)
    ctext(d, 44 - 16, name.capitalize(), font(28), "#FFFFFF")
    for j in range(7):
        x = 233 + (j - 3) * 18
        d.ellipse((x - 4, 378 - 4, x + 4, 378 + 4), fill="#FFFFFF" if j == i else "#4A4642")
    if current:
        d.ellipse((345 - 20, 108 - 20, 345 + 20, 108 + 20), fill=GREEN)
        d.line(((334, 108), (342, 116), (357, 100)), fill="#0E2A17", width=5)
    else:
        d.rounded_rectangle((233 - 80, 420 - 26, 233 + 80, 420 + 26), radius=26, fill=GREEN)
        ctext(d, 420 - 16, "Choose", font(24), "#0E2A17")
    return round_screen(img)


def settings() -> Image.Image:
    """Settings: plain black pages; the top one lists the sections (nav.c build_settings)."""
    img = Image.new("RGB", (466, 466), "#000000")
    d = ImageDraw.Draw(img)
    ctext(d, 52, "Settings", font(28), "#F2F2F2")
    y = 104
    # the real icons, the same Font Awesome glyphs LVGL draws on the keychain
    # (nav.c m_link: LV_SYMBOL_WIFI, IMAGE, VOLUME_MAX, EYE_OPEN, SETTINGS);
    # tools/guide-assets/ holds them as 4-bit masks from lv_font_montserrat_28
    for name, icon in (("Connectivity", "wifi"), ("Appearance", "image"), ("Sound & voice", "volume"),
                       ("Watching", "eye"), ("Device", "settings")):
        m = Image.open(ROOT / "tools" / "guide-assets" / f"icon-{icon}.png").convert("L")
        k = 24 / max(m.size)
        m = m.resize((round(m.width * k), round(m.height * k)), Image.LANCZOS)
        img.paste(Image.new("RGB", m.size, "#E9B48C"), (84 - m.width // 2, y + 34 - m.height // 2), m)
        d.text((114, y + 20), name, font=font(22), fill="#ECECEC")
        d.line(((372, y + 25), (380, y + 34), (372, y + 43)), fill="#6A6A6A", width=3)
        y += 56
    d.rounded_rectangle((185, 421, 281, 427), radius=3, fill="#4D4D4D")   # home bar: swipe up to close
    return round_screen(img)


def watch_card() -> Image.Image:
    """A Watching item over home: which one, a short line, the question, No and Yes (watch.c build_card)."""
    img = Image.new("RGB", (466, 466), "#000000")
    img.paste(pose("tansy", "listening"), (73, 40))
    voice_arc(img, 0.5)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((233 - 105, 52 - 20, 233 + 105, 52 + 20), radius=20, fill="#2C2C2E")
    ctext(d, 52 - 12, "1 of 2 - Mail", font(19), "#FFFFFF")
    ctext(d, 262, "Book club · Friday", font(16), TIME_GREY)
    f = font(20)
    q = "Your book club asked if you can host Friday. Want me to draft a reply?"
    lines = wrap(d, q, f, 300)
    h = len(lines) * 26 + 20
    w = max(d.textlength(l, font=f) for l in lines) + 32
    d.rounded_rectangle((233 - w / 2, 362 - h, 233 + w / 2, 362), radius=22, fill="#1C1C1E")
    for i, l in enumerate(lines):
        ctext(d, 362 - h + 10 + i * 26, l, f, "#FFFFFF")
    for cx, col, t in ((175, RED, "No"), (291, GREEN, "Yes")):
        d.rounded_rectangle((cx - 42, 400 - 30, cx + 42, 400 + 30), radius=30, fill=col)
        ctext(d, 400 - 13, t, font(22), "#FFFFFF", cx=cx)
    return round_screen(img)


def mic_badge(d, cx, cy, r=32):
    d.ellipse((cx - r - 10, cy - r - 10, cx + r + 10, cy + r + 10), outline="#5E2F78", width=6)   # the pulse
    d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=MIC_PURPLE)
    k = 1.25
    d.rounded_rectangle((cx - 5 * k, cy - 12.5 * k, cx + 5 * k, cy + 4.5 * k), radius=5 * k, fill="#FFFFFF")
    d.arc((cx - 9.5 * k, cy - 10 * k, cx + 9.5 * k, cy + 8.5 * k), 0, 180, fill="#FFFFFF", width=round(2 * k))
    d.rectangle((cx - 1.2 * k, cy + 8 * k, cx + 1.2 * k, cy + 12 * k), fill="#FFFFFF")
    d.rectangle((cx - 5.5 * k, cy + 11 * k, cx + 5.5 * k, cy + 13.5 * k), fill="#FFFFFF")


def draft_talk() -> Image.Image:
    """Changing a draft by voice: the draft dimmed behind a Chat-style
    conversation, and the pulsing purple mic while it listens."""
    img = Image.new("RGB", (466, 466), "#000000")
    d = ImageDraw.Draw(img)
    ctext(d, 30, "Draft", font(20), "#FFFFFF")
    f = font(18)
    body = ("Hi all, happy to host on Friday. Come by around seven and I'll have tea and snacks ready. "
            "Let me know if you're bringing anyone.")
    for i, l in enumerate(wrap(d, body, f, 330)):
        ctext(d, 66 + i * 26, l, f, "#3A3A3C")
    fy = font(21)
    t = "Make it say six instead"
    w = d.textlength(t, font=fy) + 32
    y = bubble(d, t, YOU_BLUE, "#FFFFFF", True, 262, x0=420 - w, f=fy)
    bubble(d, "Done, it says six now.", PAL_GREY, "#FFFFFF", False, 330, x0=52, f=fy)
    mic_badge(d, 233, 392)
    return round_screen(img)


def device(screen: Image.Image) -> Image.Image:
    """The keychain itself, with BOOT circled."""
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
    by = cy - 61
    d.ellipse((cx + R - 36, by - 46, cx + R + 46, by + 46), outline=VOICE, width=6)
    d.text((cx + R + 54, by - 14), "Press BOOT", font=font(22), fill=VOICE)
    d.text((cx + R + 30, cy + 61 - 12), "PWR", font=font(18), fill="#8C857D")
    return img


CHAT = [("What's on my calendar tomorrow?", "Dentist at 10, then lunch with your sister at 1."),
        ("Add oat milk to my shopping list", "Done, oat milk is on your shopping list.")]
MOCKS = {
    "home": lambda: home(),
    "listening": lambda: home("listening", listening=True, heard="What's the weather tomorrow"),
    "thinking": lambda: home("working", thinking=True, heard="What's the weather tomorrow?"),
    "speaking": lambda: home("idle", say="Rain after three, so take an umbrella."),
    "hearts": lambda: home(hearts=True),
    "chat": lambda: chat(CHAT),
    "apps": lambda: apps(),
    "pals": lambda: pals("flurry"),
    "settings": settings,
    "watch-card": watch_card,
    "draft-talk": draft_talk,
    "device": lambda: device(home("listening", listening=True, count=0)),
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
    "boot-tap": svg('<rect x="134" y="52" width="10" height="20" rx="3" fill="#c98be6"/><rect x="134" y="90" width="10" height="20" rx="3" fill="#5c5650"/><text x="76" y="86" font-size="18" fill="#f3ede4" text-anchor="middle">press</text>'),
}


# ------------------------------------------------------------ the guide's content

def section_rows():
    """(gesture key, label, [mock keys], text) rows for the gestures cards.
    Only the first row needs a picture; the others may have none."""
    return [
        ("boot-tap", "Press BOOT", ["listening"],
         "Start talking. Press it again to send right away, or to cancel if you haven't said anything."),
        ("swipe-up", "Swipe up on home", ["apps"],
         "Opens the app drawer. Pull it back down to close it."),
        ("swipe-up", "Swipe up while Puffs talks", [],
         "Stops it mid-sentence with two falling notes. You stay on home; the drawer doesn't open."),
        ("swipe-down", "Swipe down on home", ["chat"],
         "Opens Chat on your latest exchange."),
        ("double-tap", "Double-tap the case", [], "Wakes it, even with the screen off."),
        ("pick-up", "Pick it up", [], "Lift it and turn it toward you, like a watch, to wake it."),
    ]


MD_HEAD = """# Puffs: the guide

How to build, set up and use Puffs. [guide.html](guide.html) is the showcase
page; this is the full manual. The pictures live in
[guide-images/](guide-images/). This file is built by
`python3 tools/build_guide.py`. Edit the text there and rebuild.
"""


README_HEAD = """# Puffs: a privacy-first pocket pal

**[See the illustrated guide, with the pals animated](https://trainundrwater.github.io/puffs-keychain/)**

"""

README_TAIL = """
## Credits and licences

* **Inter** (titles, labels, buttons and speech bubbles on the keychain):
  Inter v4.1 by Rasmus Andersson ([rsms/inter](https://github.com/rsms/inter),
  official release), under the SIL Open Font License 1.1. Converted to LVGL
  fonts with lv_font_conv 1.5.3 as `firmware/main/inter_*.c`.
* **Montserrat** (icons, a fallback for symbols Inter lacks, LVGL's
  built-in sizes and the guide's pictures): SIL Open Font License 1.1.
* **Icons** (the symbols in Settings and elsewhere, built into LVGL's fonts,
  and the copies in `tools/guide-assets/`): Font Awesome Free by Fonticons,
  icons under CC BY 4.0.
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
     "Holds the pals' animations and your chat history", "https://www.amazon.com/dp/B00M55C0NS", 21.77),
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


SETUP = """
# Setup: build it, flash it, connect your Mac

## Parts and assembly

Three parts, no soldering and no 3D printing. You also need a USB-C cable
that carries data, not just charge.

{PARTS}
Prices are in US dollars, before tax.

* **The board:** It ships in its case. Leave it in there.
* **Speaker:** It comes in the box.
  * The board has two small 2-pin sockets that look alike: one for the
    speaker, one for the battery.
  * Check the labels printed beside them and plug the speaker into its own.
* **Battery:** Check the polarity before you plug it in.
  * The red wire must line up with the `+` mark on the board's battery
    socket.
  * Small battery plugs aren't standard, and some cells come wired the
    other way round. A reversed battery can destroy the charger chip.
  * If it's reversed, don't force it. Swap the two pins in the plug (a pin
    or needle lifts the little latch), or use another cell.
* **microSD card:** 32 GB or smaller, formatted FAT32.
  * Bigger cards come as exFAT, which the keychain can't read.
  * On a Mac: Disk Utility, View, Show All Devices. Pick the card itself,
    then Erase as MS-DOS (FAT) with Master Boot Record.
  * It holds the pals' animations and your last 20 chats.

## Flashing the firmware

The full walk-through, with fixes for common problems, is in
[FLASHING.md]({REPO}/blob/main/docs/FLASHING.md).

* **Tools, once (about 30 minutes):** Apple's command-line tools, a few
  Homebrew packages and Espressif's ESP-IDF 5.5.5.

```bash
xcode-select --install
brew install cmake ninja dfu-util python3
mkdir -p ~/esp && cd ~/esp
git clone -b v5.5.5 --recursive https://github.com/espressif/esp-idf.git
cd ~/esp/esp-idf && ./install.sh esp32s3
```

* **Your private settings:** Copy `firmware/config/secrets.cfg.example` to
  `firmware/config/secrets.cfg` and fill it in.
  * Your Wi-Fi name and password. It must be a 2.4 GHz network.
  * A sync token: a long random string the keychain and the Mac share.
    `python3 tools/set_sync_token.py` makes one and writes it to both places.
  * Your Mac's address, for example `http://your-mac.local:8765`. The name is
    in System Settings, General, Sharing, Local hostname.
  * Git ignores this file, so it never ends up on GitHub.
* **Flash it:** Plug the board in with the data cable, then:

```bash
. ~/esp/esp-idf/export.sh     # once per Terminal window
cd firmware
./flash.sh 0                  # day one: a self-test of screen, touch, mics, card and buttons
./flash.sh 5                  # the everyday firmware
```

* **What the numbers mean:** `0` is a hardware check. `5` is the full
  Puffs. The steps in between were stepping stones while it was built, and
  you can skip them.
* **Closing the log:** The flash ends in a live log. Quit it with Ctrl+].

## Your Mac: the bridge

The bridge is a small Python program, `companion/puffs_bridge.py`. It hears
what you said, asks Claude, speaks the answer, and keeps an eye on your mail.
Leave it running while you use Puffs.

```bash
brew install whisper-cpp
mkdir -p ~/Puffs/models
curl -L -o ~/Puffs/models/ggml-base.en.bin \\
  https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-base.en.bin
cd companion
python3 -m venv .venv && .venv/bin/pip install --require-hashes -r requirements.txt
mkdir -p ~/.config/puffs && cp config.example.json ~/.config/puffs/config.json
ant auth login                    # or set ANTHROPIC_API_KEY
.venv/bin/python puffs_bridge.py  # leave it running
```

* **Settings file:** `~/.config/puffs/config.json`, on your Mac only.
  * `token` must match the firmware's (`set_sync_token.py` does this).
  * `vault` is the folder Puffs writes to, `~/Documents/Puffs` by default.
    Open it in Obsidian as a vault if you like.
* **First run:** macOS may ask whether Python can accept incoming
  connections. Allow it, or the keychain can't reach the bridge.
* **Speech to text:** whisper.cpp turns your voice into text on the Mac.
  * Your words show up on the keychain while you're still talking.
  * No audio leaves your Mac. Only the text goes to Claude.
* **Spoken replies:** The bridge turns each sentence into speech and sends
  it to the keychain's speaker as it goes.
  * By default it uses the Mac's own voice (`"voice"` picks one; `say -v '?'`
    lists them).
  * For a warmer voice, set `"tts": "kokoro"` and put the Kokoro package in
    its own environment, `companion/.venv-tts`. The bridge starts the voice
    server itself, and falls back to the Mac voice if it isn't there.
  * With Kokoro you can pick Ava, Bella, Michael or Emma on the keychain.
* **Email drafts:** Drafts only, never sent. Puffs has no way to send mail.
  * "Draft a reply saying Friday works" makes one draft. Ask for changes
    and the same draft is updated, so there's only ever one version.
  * Every draft is saved in the vault's `Drafts/` folder.
  * To also put it in your Gmail or Fastmail drafts folder, list your
    accounts under `"mail_accounts"`. The setup for each is in
    [companion/README.md]({REPO}/blob/main/companion/README.md).
  * With several accounts, say which: "from my work email".
  * Watching (below) also needs to read your mail: a Gmail app password or
    a Fastmail token with mail access.
* **Calendar:** Ask "what's on tomorrow?". Puffs reads the Calendar app,
  never changes it.
  * Build the small calendar reader once with `companion/calendar/build.sh`
    (it needs Apple's command-line tools).
  * The first time, macOS asks whether Puffs Calendar may use your
    calendars. Say yes.
* **Other things it can do:** Search and add to your notes in the vault,
  keep lists like `Lists/Shopping.md`, and search the web (at most two
  searches a question).
* **Your style:** Put writing rules in `Style.md` in the vault, and answers
  and drafts follow them.
"""

USING = """
# Using it: your pal day to day

## Home

![Home]({home})

* **Your pal:** It lives on pure black and breathes and blinks while
  nothing's happening.
* **The orange badge:** The number at the top counts Watching items, things
  waiting on you. Tap it to go through them.
* **Dozing:** After about a minute of nothing, the screen dims, the pal
  falls asleep and Z's drift up from its head.
  * Tap the screen, press BOOT, double-tap the case or pick it up to wake
    it. It shakes off the Z's and waves.

## Talking to your pal

![Listening]({listening}) ![Thinking]({thinking}) ![Speaking]({speaking})

* **Or just say "Hey Muse":** While it's plugged in, saying "Hey Muse" (or
  "Hi Muse") does the same as pressing BOOT. Then ask your question; a pause
  sends it. It works from across the room.
  * Settings, Sound & voice, Wake word: tap it to switch between Hey Muse,
    Hey Puffs and Off.
  * "Hey Puffs" is our own word, trained on the Mac. It appears once its model
    is on the card (see BUILDING.md) and is still being tested.
  * The word is heard on the keychain itself: nothing leaves it until then.
* **Press BOOT and talk:** Two rising notes, and the pal leans in to listen.
  * You can start talking as you press. The moment before is kept.
  * Holding BOOT while you talk and letting go works too.
* **The purple arc:** A thick purple arc round the top-right of the rim,
  with white dots that bounce with your voice, means it's listening.
  * It shows on home and in Chat, only while the mic is open.
* **Your words:** They appear a word at a time in a blue bubble as you speak.
* **Stopping:** A short pause after you finish sends it.
  * Press BOOT again to send at once. If you haven't said anything yet,
    that cancels instead.
  * If you never start talking, it gives up after 15 seconds.
  * Two falling notes mean it has stopped listening.
* **Thinking:** The pal works on its laptop with a "One sec…" bubble.
* **The answer:** Puffs says it out loud, and the words appear in a white
  bubble as they're spoken.
  * A long answer grows, then scrolls with the words.
  * To read answers in Chat instead, turn on Settings, Sound & voice,
    Replies in chat.
* **Follow-ups:** In Chat, after each answer the rising chime plays, then
  it listens for you, like a call. The mic opens only once the chime has
  finished, so it never hears itself. Just keep talking, or say nothing and
  it stops with two falling notes. On home, follow-ups listen without a
  chime.
* **Turn by turn:** It never listens while it's talking, and it never
  listens on its own: the mic opens only when you press, tap or speak after
  its chime.
* **Cut in:** Press BOOT while it's talking. The voice stops, the whole
  answer appears, and it listens to you straight away, with no chime. Pause
  when you're done and it answers that.
* **Pauses:** While you talk, it waits for a real pause (over a second) once
  the words have stopped coming in, so a breath mid-sentence doesn't cut you
  off.
* **Stop it:** Swipe up at any point: while it listens, thinks or speaks.
  It stops with two falling notes and home goes back to the plain pal.
  While it's listening, nothing is sent.
* **If something's wrong:** A short message shows for a few seconds, like
  "Can't reach your Mac" or "Not on Wi-Fi".

## Buttons and gestures

""" + "{CARDS}" + """
| Do this | It does |
|---|---|
| Press BOOT | Start talking; press again to send now or cancel |
| Swipe up on home | The app drawer |
| Swipe up while Puffs talks | Stops it, stays on home |
| Swipe down on home | Chat |
| Tap, double-tap the case, pick it up, or press BOOT | Wakes it |
| Swipe up from the bottom of Pals or Settings | Back home |
| Swipe right on a page | Back, following your finger |
| Press PWR once | Rest the screen: just a small green dot |
| Hold PWR several seconds | Power off |

## The app drawer

![The app drawer]({apps})

* **Swipe up on home:** Four apps: Chat, Pals, Watching and Settings.
  * Each icon squishes when you tap it.
  * The red number on Watching is how many items wait on you.
* **Close it:** Pull down from anywhere. The grabber at the top shows where.
* **Incognito:** The pill above the apps turns all sound off: no chimes, no
  spoken replies. You still talk to it as usual, and the answers come as
  text only. The Mac doesn't make the voice at all, so answers arrive
  sooner.
  * On, the pill turns white, and a small hat-and-glasses icon sits beside
    the battery number on home.
  * Chats and memories are still saved; only the sound is off.
  * It stays on after a restart until you tap it again.

### Chat

![Chat]({chat})

* **Your conversation:** Your words in blue on the right, Puffs' in grey on
  the left, with the time above.
  * Swipe down on home is a shortcut to it.
  * Drag to scroll back. Your last 20 exchanges are kept on the card, so
    they're still there after a restart.
* **Talking in Chat:** Press BOOT, or just speak. When Chat is open and
  quiet it chimes once and listens for a few seconds. Later turns don't
  chime: it just listens again after each answer.
  * While your words are being written down, a blue bubble with three
    white dots stands in for them.
  * The purple arc shows while it listens, like on home.
* **Close it:** Drag up from the grabber at the bottom. It also closes by
  itself after about 20 quiet seconds.
  * Closing it while Puffs talks stops the voice. The answer is still saved.

### Pals

![Pals]({pals})

* **Browse:** Swipe left or right. The pal in view is big in the middle,
  its neighbours small at the sides.
* **Choose:** Makes it your pal, and the keychain remembers it.
  * Your current pal has a green check instead.
  * A pal whose files aren't on the card says "Not on card".
  * Pals come in different sizes. Switching to one of another size
    restarts the keychain once.
* **The pals:** Tansy, Moss, Pip, Fox, Zip, Flurry the snowman and
  Juniper the reindeer.
  * Moss, Pip and Fox are tall head-and-shoulders pals that sit on the
    bottom edge of the screen.
* **Close it:** Swipe up from the bottom.

### Haptics

* **Feel the taps:** A small motor inside gives iOS-style taps: a click as
  you press, soft detents as a slider moves, a buzz when something fails.
* **The Haptics app:** Try every pattern in the Library, tune how strong
  taps feel in Settings, and make your own in Make and Explore.

### Watching

![A Watching item]({watch-card}) ![Changing a draft]({draft-talk})

* **What it watches:** Every 15 minutes the Mac looks at your new mail and
  your to-do list (`Lists/To-Do.md` in the vault).
  * Claude picks out what needs you: a real person asking something, or a
    to-do an email would move along. Newsletters, receipts and
    notifications are skipped.
  * Each one becomes a short spoken question.
* **An item:** Tap the orange badge, or a row in Watching. Puffs asks the
  question out loud.
  * Tap No (red) or Yes (green), or press BOOT and answer out loud.
  * You can also say things like "I already replied", "remind me
    tomorrow" or "stop flagging these".
  * Swipe left to skip to the next one. Swipe up to go home; it stays
    waiting.
* **Yes makes a draft:** "Writing your draft…", then the draft itself, saved
  to your mail's drafts folder.
* **Changing a draft by voice:** Tap Change, or press BOOT. It works like
  Chat.
  * The draft dims behind the conversation.
  * Your words appear in blue on the right, Puffs' answers in grey on the
    left, and Puffs says them out loud.
  * A pulsing purple mic at the bottom means it's listening.
  * Ask for a change ("make it shorter") and the draft updates. Ask a
    question and Puffs just answers it.
* **Looks good:** Marks it done. The draft waits in your drafts folder.
* **The buttons:** One style everywhere: No is red, Yes and Looks good are
  green.
* **Nothing is ever sent:** Puffs only makes drafts. You send them yourself,
  from your mail app.
* **Your own watches:** Ask Puffs to keep an eye on something, like "tell
  me if I get an email from Dana" or "watch for concert tickets in
  Seattle".
  * It says its plan and asks "Watch it?". Tap Watch it (green) or Cancel
    (red), or just say yes, no or a change ("check it hourly").
  * Once it's saved, Puffs says "Sounds good, I'll take it from here."
  * Mail and to-do watches are checked every 15 minutes, web watches daily
    (or hourly). A one-off watch ends once it finds what you asked for.
  * Up to 10 at a time. A hit joins the items waiting on you.
* **The Watching app:** The items waiting on you, your watches under
  Keeping an eye on (tap one to hear how it's going, with Stop and Keep),
  "+ New watch", the drafts it made, and Watching settings.
  * Swipe up anywhere to close it, once the list is at its end.
  * Mail, To-do list and Drafts can each be switched off.
  * How often: 5, 15 or 60 minutes, and when it last checked.
* **What it needs:** A mail account it can read: Gmail with an app password,
  or Fastmail with a token that has mail access. A drafts-only Gmail
  sign-in can't read mail, so Watching skips it and says so.

## Settings

![Settings]({settings})

* **Getting around:** Tap a row to open its page. Swipe right to go back:
  the page follows your finger with the last one sliding in underneath, and
  it goes back once you let go past about a third (or flick). The same works
  in Haptics and Watching, and short pages stretch and spring back.
  Swipe up from the bar at the bottom to go home.
* **Connectivity:** The Wi-Fi network, and whether the Mac is Online or
  Not found.
* **Appearance:**
  * Brightness: a slider. Dozing dims relative to it.
  * Dark mode: on by default. Off switches the drawer, Pals, Settings,
    Chat and Watching to light. Home stays black.
* **Sound & voice:**
  * Volume, with a chime so you hear the level.
  * Boost: louder than the top of the volume slider.
  * Volume and Boost show when the speaker is turned on in the
    firmware.
  * Voice: the voices your Mac offers. Tap one and it says hello in it.
  * Replies in chat: off by default, so Puffs answers on home. On sends
    answers to Chat.
* **Watching:** Opens the Watching app.
* **Device:** Live status for Wi-Fi, battery, Mac and card.
  * Always on is an experiment, off by default.

## Battery and sleep

* **Charging:** Plug in USB-C. The board's charger chip does the rest.
  * It charges gently, at 200 mA, and starts a flat cell at 25 mA.
  * It slows down by itself if it gets hot.
* **Full is 4.1 V:** Charging always stops there, a little short of the
  cell's 4.2 V, which is kinder to a battery that mostly sits plugged in.
* **How full:** Settings, Device, Battery shows it, like "85% - Charging",
  in steps of 5, with 4.1 V as 100%.
  * The charger chip's fuel gauge learns a new battery over its first full
    charge. Until then the percentage is estimated from the voltage.
* **Low battery:** Below 3.3 V on battery, Puffs finishes what it's doing
  and turns itself off cleanly. Plug it in to charge.
* **Resting, plugged in or not:** After a minute idle, everything goes dark
  except the Z's floating up. Three minutes later only a small green dot is
  left, so you know it's still on.
  * Press PWR once to rest it straight away: just the green dot.
* **The status bar:** The battery icon is white and fills with the charge
  left, with a small bolt while it charges. It turns red at 20% or below on
  battery.
* **On battery:** It never turns itself off just for sitting idle.
  * A tap, BOOT or the wake word brings it back.
  * It only powers off by itself when the battery is truly empty (below
    3.3 V).
* **Battery polarity:** If you ever swap the battery, check the red wire
  against the `+` mark again before plugging it in. Some batteries come wired
  the other way round, and the plug still fits: if the keychain shows "No
  battery", unplug it and check the wires.
"""

PALS_HOWTO = """
## Making your own pals

* **The sheet:** One PNG with four rows, in this order: idle, listening,
  talking, wake.
  * Every frame is a square cell: 288, 320, 380 or 466 px. The current
    pals use 380.
  * Each row is one 2.6 second loop. About 48 frames a row plays smoothly;
    12 looks choppy.
  * Draw on pure black. Black is "off" on this screen, and it's what home
    looks like around your pal.
  * Thinking and sleep are made for you: thinking reuses listening, and
    sleep is a dimmed idle.
  * Wake plays once, when the pal wakes from a doze.
* **Which slot:** The Pals page lists a fixed set of names: tansy, moss,
  pip, fox, zip, flurry and juniper. Name your sheet after one, or use `--name`,
  to put your art in that slot.
* **Convert it:** `tools/sprites_to_sd.py` turns the sheet into the files
  the keychain plays, in `puffs/sprites/<name>/` under the folder you give.

```bash
/usr/bin/python3 -m pip install --user pillow numpy   # once
python3 tools/sprites_to_sd.py zip.png ~/Puffs/pals            # into a folder on the Mac
python3 tools/sprites_to_sd.py zip.png /Volumes/<your card>    # or straight onto the card
```

* **Upload over Wi-Fi:** The card can stay in the keychain.

```bash
python3 tools/puffs_upload_pals.py --src ~/Puffs/pals zip
```

* **How the upload works:** The files go to `puffs/sprites/zip.new` and
  swap in once they've all arrived.
  * The old set is kept beside it as `zip.old-1`. Nothing is deleted.
  * It reads the token from your Mac's settings file and never prints it.
* **Finding the keychain:** The tool tries `puffs.local` first, then the
  address the bridge last saw. `--host <address>` overrides both.
* **Then pick it:** Swipe up, Pals, Choose.

## The pals and their moods

Pick one to see its moods. These are the older Tansy, Flurry and Juniper
sheets in `avatar/sheets/`; every pal has the same moods.

| Pose | | When you see it |
|---|---|---|
"""

TROUBLE = """
## Troubleshooting

* **"Can't reach your Mac", or Mac says Not found:**
  * Is `puffs_bridge.py` running?
  * Are the keychain and the Mac on the same Wi-Fi?
  * Does `CONFIG_PUFFS_BRIDGE_URL` in `secrets.cfg` match your Mac's Local
    hostname, with port 8765? Flash again after changing it.
  * Did macOS ask about incoming connections for Python? Allow it in System
    Settings, Network, Firewall.
  * Is the token the same in `secrets.cfg` and your Mac's settings file?
    `python3 tools/set_sync_token.py` sets both, then flash again.
* **"Not on Wi-Fi":** Check the Wi-Fi name and password in `secrets.cfg`. It
  must be a 2.4 GHz network.
* **No voice, only text:**
  * Was it built with the speaker off (`CONFIG_PUFFS_SPEAKER=n`)? It's on by default.
  * Is Silent off, and the volume up, in Settings, Sound & voice?
  * Is the speaker in the speaker socket, not the battery one?
* **The voice list says "Mac offline":** The keychain can't reach the
  bridge. See the first item.
* **A plainer voice than you picked:** The Kokoro voice server isn't
  running, so the bridge used the Mac voice. Check that
  `companion/.venv-tts` exists and the bridge's log.
* **"No card", "Not on card", or a simple drawn critter instead of your pal:**
  * The card must be 32 GB or smaller and FAT32.
  * The pal's files must be in `puffs/sprites/<name>/` on the card.
* **Watching stays empty:**
  * It needs a mail account it can read (see Watching).
  * Watching settings shows when it last checked, and a note if a mail
    account was skipped.
* **"Gmail sign-in expired":** Run `python3 puffs_mail.py login <account>`
  in `companion/` again.
* **Calendar questions fail:** Allow Puffs Calendar in System Settings,
  Privacy & Security, Calendars.
* **The upload tool can't find the keychain:** Pass `--host` with its
  address, or let the bridge see it once.
* **The Mac can't find the board when flashing:** Try another USB-C cable
  (data, not charge-only), straight into the Mac.
  * Still stuck: hold BOOT while you plug it in, then flash again.
  * More fixes are in [FLASHING.md]({REPO}/blob/main/docs/FLASHING.md).
"""

WHAT_IT_IS = """## What it is

Puffs is a privacy-first pocket pal: a little animated character on a round
1.75-inch AMOLED keychain, built on Waveshare's ESP32-S3 board. Press a
button and talk. A small program on your Mac hears you, asks Claude, and the
pal answers out loud.

* **Your Mac does the listening:** Speech becomes text on your Mac, with
  whisper.cpp. Only text goes to Claude.
* **The keychain stays home:** It talks only to your Mac, over your home
  Wi-Fi.
* **Drafts, never sent:** Puffs can write email drafts for you. It never
  sends anything.
* **Secrets stay out of git:** Wi-Fi details and tokens live in files git
  ignores.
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
        full = make()
        img = full.resize((full.width * 260 // 466, full.height * 260 // 466), Image.LANCZOS)
        md_img[key] = keep(key, img, "JPEG", quality=85)
        big = full.resize((full.width * 480 // 466, full.height * 480 // 466), Image.LANCZOS)
        buf = io.BytesIO()
        big.save(buf, "JPEG", quality=84)              # the web page gets sharper pictures
        data[key] = "data:image/jpeg;base64," + base64.b64encode(buf.getvalue()).decode()

    POSES = [("idle", "Idle", "Nothing's happening. It breathes and blinks."),
             ("listening", "Listening", "The mic is open: you pressed BOOT, or it's waiting for a follow-up."),
             ("working", "Thinking", "Working on its laptop while the Mac and Claude find the answer."),
             ("sleep", "Sleep", "Dozing after a minute of nothing, with Z's drifting up."),
             ("wake", "Wake", "Just woke up: it shakes off the Z's and waves.")]
    for name, _ in CHARACTERS:
        sh = sheet(name)
        cell = sheet_cell(sh)
        n = sh.width // cell
        for state, *_ in POSES:
            row = STATES.index(state)
            if row >= sh.height // cell:
                continue
            fr = [sh.crop((i * cell, row * cell, (i + 1) * cell, (row + 1) * cell)).resize((150, 150), Image.LANCZOS)
                  for i in range(n)]
            md_img[f"{name}-{state}"] = keep(f"{name}-{state}", fr[0], "WEBP", save_all=True, append_images=fr[1:],
                                              duration=2600 // n, loop=0, quality=60, method=6)
    POSES = [p for p in POSES if f"tansy-{p[0]}" in md_img]

    def pic(text):
        return re.sub(r"\(\{([a-z-]+)\}\)", lambda m: f"({md_img[m.group(1)]})", text)

    cards = "".join(f"* **{label}:** {text}\n" + ("  " + " ".join(f"![{label}]({md_img[m]})" for m in mocks) + "\n" if mocks else "")
                    for g, label, mocks, text in section_rows())

    # ---------- Markdown
    # what Puffs is and how you use it first, the technical setup last (owner, 9 Dec)
    def split(text):
        out = {}
        for chunk in re.split(r"(?m)^(?=## )", text):
            m = re.match(r"## (.+)", chunk)
            if m:
                out[m.group(1).strip()] = chunk.rstrip("\n") + "\n\n"
        return out
    moods = "".join(f"| {label} | ![{label}]({md_img['tansy-' + st]}) | {text} |\n" for st, label, text in POSES)
    sec = {}
    sec.update(split(SETUP.replace("{PARTS}", parts_table()).replace("{REPO}", REPO)))
    sec.update(split(pic(USING).replace("{CARDS}", cards + "\n")))
    sec.update(split(PALS_HOWTO))
    sec["The pals and their moods"] = sec["The pals and their moods"].rstrip("\n") + "\n" + moods + "\n"
    sec.update(split(TROUBLE.replace("{REPO}", REPO)))
    ORDER = [("Using it: your pal day to day", ["The pals and their moods", "Buttons and gestures", "Home", "The app drawer",
                                              "Talking to your pal", "Settings", "Making your own pals", "Battery and sleep"]),
             ("Setup: build it, flash it, connect your Mac", ["Parts and assembly", "Flashing the firmware",
                                                              "Your Mac: the bridge", "Troubleshooting"])]
    md = [MD_HEAD, "\n" + WHAT_IT_IS]
    used = set()
    for part, names in ORDER:
        md.append(f"\n# {part}\n\n")
        for n in names:
            md.append(sec[n])
            used.add(n)
    missing = set(sec) - used
    assert not missing, f"sections left out of the order: {missing}"
    # docs/GUIDE.md is hand-written now (20 Dec docs sweep): this text went stale behind it, so it is no longer written out.

    # README.md is written by hand to match the showcase (owner, 10 Dec), and
    # the old pictured manual (manual.html) is gone: guide.html
    # (tools/build_showcase.py) is the page.
    print(f"{len(data)} pictures")


# ------------------------------------------------------------ tiny Markdown -> HTML for this guide

CSS = """
/* VOICE: warm, playful gadget manual; short sentences, one idea per row
   IDEA: the keychain's own screens: round amber, cream bubbles, charcoal glass
   PICTURE: the device in the hero, then each screen beside its words
   COLOUR and TYPE: cream ground, charcoal hero, amber lead; Nunito
   LAYOUT: hero, sticky menu, alternating picture/text rows, critter picker, tables */
:root{color-scheme:light dark;--bg:light-dark(#fbf6ee,#151210);--panel:light-dark(#fff,#201b17);--ink:light-dark(#2a2420,#f3ede4);--muted:light-dark(#6f655b,#b9ae9f);--amber:#f2be4a;--orange:#ee8a2a;--green:#2fb85c;--line:light-dark(#eadfce,#332b25);--code:light-dark(#f3eadc,#2a231e)}
:root[data-theme=light]{color-scheme:light}:root[data-theme=dark]{color-scheme:dark}
*{box-sizing:border-box;min-width:0}
body{margin:0;background:var(--bg);color:var(--ink);font:17px/1.6 Nunito,system-ui,sans-serif;overflow-x:clip}
html{scroll-padding-top:72px;scroll-behavior:smooth}
a{color:var(--orange)} code{background:var(--code);padding:1px 6px;border-radius:6px;font-size:.88em;overflow-wrap:anywhere}
pre{background:#1b1714;color:#f3ede4;padding:16px 18px;border-radius:14px;overflow-x:auto;font-size:14px}
pre code{background:none;padding:0;border-radius:0;color:inherit;font-size:inherit;overflow-wrap:normal;white-space:pre}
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
        cls = ' class="device"' if key == "device" else ""
        return f'<img{cls} src="{data[key]}" alt="{html.escape(alt)}">'

    lines = md.split("\n")
    # --- split into ## sections, each a list of tokens
    sections, cur = [], None
    i = 0
    while i < len(lines):
        ln = lines[i]
        if ln.startswith("# "):
            if ":" in ln and ln[2:].split(":")[0] in ("Setup", "Using it"):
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

    TAGS = {}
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
        if title == "What it is":   # its words go in the hero; its list stays as a section
            idea = " ".join(v for k, v in tokens if k == "p")
            tokens = [t for t in tokens if t[0] != "p"]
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
        alt = ' class="alt"' if title in ("What it is", "Flashing the firmware", "Talking to your pal", "The app drawer", "Battery and sleep", "The pals and their moods") else ""
        out.append(f'<section id="{sid}"{alt}><div class="wrap"><h2>{html.escape(title)}</h2>{"".join(body)}</div></section>')

    hero = (f'<header class="hero"><div class="wrap"><div><h1>Puffs, a pocket pal that <span>keeps everything yours</span></h1>'
            f"<p>{idea}</p>"
            '<div class="pills"><span>Round 1.75" AMOLED</span><span>Speech stays on your Mac</span><span>Drafts, never sent</span><span>Only text goes to Claude</span></div></div>'
            f'<figure><img src="{data["device"]}" alt="The keychain listening, with the BOOT button circled"></figure></div></header>')
    return ('<!DOCTYPE html>\n<html lang="en"><head><meta charset="utf-8">'
            '<meta name="viewport" content="width=device-width, initial-scale=1">'
            "<title>Puffs: the guide</title>"
            '<meta name="claude:search" content="The user guide for Puffs, a privacy-first round-screen keychain pal that talks to a bridge on your Mac. '
            'Parts, flashing, Mac setup, talking to it, the app drawer, Watching and drafts, settings, battery care, making pals and troubleshooting. '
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
