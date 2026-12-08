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
import re
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
DOCS = ROOT / "docs"
IMGDIR = DOCS / "guide-images"
STATES = ["idle", "listening", "thinking", "saved", "working", "weather", "notes", "confirm",
          "sleep", "dizzy", "fall", "wake"]   # wake: optional 12th row
CHARACTERS = [("tansy", "Tansy the fox"), ("flurry", "Flurry the snowman"), ("juniper", "Juniper the reindeer")]
FONT = ROOT / "tools" / "fonts" / "Montserrat-Bold.ttf"   # same face as the keychain's text
C_YOU, C_PAL, C_PAL_INK, C_MUTED = "#EE8A2A", "#F3EDE4", "#2A2724", "#BDB3A6"
GREEN = "#34D36B"        # always-on recording: outer edge ring + label
ASK = "#C9A8FF"          # quick-ask ring (avatar.c COL_ASK)
REC = "#FF4D5E"          # note ring (avatar.c COL_REC)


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


def ctext(d, y, text, f, fill):
    w = d.textlength(text, font=f)
    d.text(((466 - w) / 2, y), text, font=f, fill=fill)


def battery_icon(d, x, y, pct=0.84, col="#F3EDE4", charging=False):
    d.rounded_rectangle((x, y, x + 30, y + 15), radius=3, outline=col, width=2)
    d.rectangle((x + 31, y + 4, x + 33, y + 11), fill=col)
    d.rectangle((x + 4, y + 4, x + 4 + int(22 * pct), y + 11), fill=col)
    if charging:
        d.polygon([(x + 17, y - 3), (x + 10, y + 9), (x + 15, y + 9), (x + 13, y + 19), (x + 21, y + 6), (x + 16, y + 6)],
                  fill="#F2C14E", outline="#000000")


def wifi_icon(d, cx, by, col="#F3EDE4"):
    for r in (6, 12, 18):
        d.arc((cx - r, by - r, cx + r, by + r), 225, 315, fill=col, width=3)
    d.ellipse((cx - 2, by - 2, cx + 2, by + 2), fill=col)


def sync_icon(d, cx, cy, col="#F3EDE4"):
    d.line((cx, cy + 8, cx, cy - 6), fill=col, width=3)
    d.polygon([(cx - 7, cy - 2), (cx + 7, cy - 2), (cx, cy - 10)], fill=col)
    d.line((cx - 9, cy + 10, cx + 9, cy + 10), fill=col, width=3)


def status_line(d, y=398):
    """The small status line: battery, Wi-Fi, files waiting to sync."""
    f = font(21)
    parts = ["84%", "3 to sync"]
    w = 34 + 8 + d.textlength(parts[0], font=f) + 22 + 24 + 22 + 22 + 6 + d.textlength(parts[1], font=f)
    x = (466 - w) / 2
    battery_icon(d, x, y + 4)
    x += 42
    d.text((x, y), parts[0], font=f, fill=C_MUTED)
    x += d.textlength(parts[0], font=f) + 22
    wifi_icon(d, x + 12, y + 20, C_MUTED)
    x += 24 + 22
    sync_icon(d, x + 9, y + 10, C_MUTED)
    x += 28
    d.text((x, y), parts[1], font=f, fill=C_MUTED)


def always_on(d):
    """Thin green ring on the very edge plus a label at the top."""
    d.ellipse((2, 2, 463, 463), outline=GREEN, width=5)
    f = font(17)
    t = "Always-on recording"
    w = d.textlength(t, font=f) + 18
    x = (466 - w) / 2
    d.ellipse((x, 59, x + 10, 69), fill=GREEN)
    d.text((x + 18, 54), t, font=f, fill=GREEN)


def home(state="idle", name="tansy", ring="", status=False, aon=False, caption="") -> Image.Image:
    img = Image.new("RGB", (466, 466), "#000000")
    img.paste(pose(name, state), (73, 58 if (status or caption) else 73))
    d = ImageDraw.Draw(img)
    if ring:   # activity rings sit 12 px in, so the always-on ring stays visible outside them
        d.ellipse((14, 14, 451, 451), outline=ring, width=9)
    if aon:
        always_on(d)
    if status:
        status_line(d)
    if caption:
        ctext(d, 392, caption, font(21), C_MUTED)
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


def chat(pairs, mini_state="idle", name="tansy") -> Image.Image:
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
    img.paste(pose(name, mini_state, size=112), (177, 346))
    return round_screen(img)


def doc_icon(d, cx, cy, col):
    d.rounded_rectangle((cx - 14, cy - 18, cx + 14, cy + 18), radius=4, fill=col)
    for i in range(3):
        d.rectangle((cx - 8, cy - 9 + i * 8, cx + 8, cy - 6 + i * 8), fill="#57524D")


def gear_icon(d, cx, cy, col):
    import math
    pts = []
    for i in range(16):
        r = 19 if i % 2 == 0 else 14
        a = math.pi * 2 * i / 16
        pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    d.polygon(pts, fill=col)
    d.ellipse((cx - 11, cy - 11, cx + 11, cy + 11), fill=col)
    d.ellipse((cx - 6, cy - 6, cx + 6, cy + 6), fill="#8A8580")


def tray(selected=0) -> Image.Image:
    img = Image.new("RGB", (466, 466), "#000000")
    img.paste(pose("tansy", "idle"), (73, 73))
    img = Image.blend(img, Image.new("RGB", img.size, "#000000"), 0.55)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((96, 236, 370, 408), radius=30, fill="#E4E1DC")
    d.rounded_rectangle((210, 248, 256, 254), radius=3, fill="#B9B4AE")
    for i, (label, icon) in enumerate((("Notetaker", doc_icon), ("Settings", gear_icon))):
        cx = 178 + i * 110
        sel = i == selected
        box = (cx - 42, 268, cx + 42, 352)
        if sel:
            d.rounded_rectangle((box[0] - 5, box[1] - 5, box[2] + 5, box[3] + 5), radius=26, outline="#3F3B37", width=3)
        d.rounded_rectangle(box, radius=22, fill="#57524D" if sel else "#8A8580")
        icon(d, cx, 310, "#FFFFFF")
        f = font(17)
        w = d.textlength(label, font=f)
        d.text((cx - w / 2, 362), label, font=f, fill="#2A2724" if sel else "#4A4540")
    return round_screen(img)


def notetaker(recording=True) -> Image.Image:
    img = Image.new("RGB", (466, 466), "#F2BE4A")
    d = ImageDraw.Draw(img)
    d.ellipse((92, 118, 222, 248), fill="#F0A030")              # voice disc
    for i, h in enumerate((10, 22, 34, 22, 14)):
        x = 129 + i * 14
        d.rounded_rectangle((x, 183 - h, x + 7, 183 + h), radius=3, fill="#FFFFFF")
    d.ellipse((240, 116, 376, 252), fill="#000000")              # pal disc
    disc = pose("tansy", "notes" if recording else "idle", size=150)
    m = Image.new("L", (150, 150), 0)
    ImageDraw.Draw(m).ellipse((8, 8, 141, 141), fill=255)
    img.paste(disc, (233, 109), m)
    d = ImageDraw.Draw(img)
    big, small = font(34), font(13)
    x = 112
    if recording:
        d.ellipse((x, 283, x + 9, 292), fill="#C9381F")
        d.text((x + 14, 277), "REC", font=font(17), fill="#C9381F")
    else:
        d.text((x - 6, 277), "READY", font=font(17), fill="#8A5A12")
    x = 200
    for num, unit in (("01", "MIN"), ("22", "SEC")) if recording else (("00", "MIN"), ("00", "SEC")):
        d.text((x, 268), num, font=big, fill="#5A3A0A")
        x += d.textlength(num, font=big) + 4
        d.text((x, 285), unit, font=small, fill="#5A3A0A")
        x += d.textlength(unit, font=small) + 16
    col, label = ("#C9381F", "Stop") if recording else ("#EE7A1E", "Start")
    d.rounded_rectangle((113, 326, 353, 390), radius=32, fill=col)
    ctext(d, 340, label, font(30), "#FFFFFF")
    return round_screen(img)


def settings() -> Image.Image:
    """Settings: a status screen. Read-only for now."""
    img = Image.new("RGB", (466, 466), "#000000")
    d = ImageDraw.Draw(img)
    ctext(d, 52, "Settings", font(26), "#FFFFFF")
    lab, val = font(19), font(22)
    rows = [("Battery", "84%", "battery"), ("Wi-Fi", "Connected", "wifi"), ("Mac", "Online", None),
            ("Waiting to sync", "3 files", "sync"), ("Always-on", "On", "aon")]
    y = 112
    for i, (k, v, icon) in enumerate(rows):
        d.text((70, y + 3), k, font=lab, fill=C_MUTED)
        fill = GREEN if icon == "aon" else "#FFFFFF"
        w = d.textlength(v, font=val)
        d.text((396 - w, y), v, font=val, fill=fill)
        if icon == "battery":
            battery_icon(d, 396 - w - 46, y + 6, charging=True)
        if icon == "aon":
            d.ellipse((396 - w - 22, y + 8, 396 - w - 10, y + 20), fill=GREEN)
        if i < len(rows) - 1:
            d.line((70, y + 42, 396, y + 42), fill="#2E2A27", width=2)
        y += 56
    ctext(d, 398, "Charging", font(16), "#7E766D")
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


MOCKS = {
    "home": lambda: home(),
    "status": lambda: home(status=True),
    "chat": lambda: chat([("Add oat milk to my list", "Done, oat milk is on your shopping list."),
                          ("What's the weather?", "Rain after 3, so grab the umbrella.")]),
    "live": lambda: chat([("Add oat milk to my list", "Done, oat milk is on your shopping list."),
                          ("What's on my calendar", None)], mini_state="listening"),
    "working": lambda: chat([("Find my notes from Tuesday", "...")], mini_state="working"),
    "walkie": lambda: device(chat([("What's the weather?", "Rain after 3, so grab the umbrella."),
                                   ("Add oat milk", None)], mini_state="listening")),
    "pwr": lambda: device(home(aon=True), mark="pwr"),
    "asking": lambda: home("listening", ring=ASK),
    "tray": lambda: tray(0),
    "tray-settings": lambda: tray(1),
    "notes-ready": lambda: notetaker(False),
    "notes-rec": lambda: notetaker(True),
    "always-on": lambda: home(aon=True),
    "always-on-asking": lambda: home("listening", ring=ASK, aon=True),
    "settings": settings,
    "dizzy": lambda: home("dizzy", caption="Whoa... so dizzy"),
    "fall": lambda: home("fall", caption="Oof!"),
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
    """(gesture key, label, [mock keys], text) rows for the other-gestures section."""
    return [
        ("swipe-down", "Swipe down", ["chat"],
         "Drag down from anywhere on the screen, the middle too. The chat opens on your latest exchange, with the critter shrunk to the bottom. Drag down to scroll back through older ones."),
        ("swipe-up", "Swipe up in the chat", ["home"],
         "At the newest message, swipe up (or drag up from the small critter) to close the chat."),
        ("tap", "Tap the screen", ["status"],
         "Wakes it and shows the status line for a few seconds."),
        ("double-tap", "Double-tap the case", ["status"],
         "Also wakes it, even with the screen off or asleep on battery."),
        ("pick-up", "Pick it up", ["status"],
         "Lift it and turn it toward you, like a watch. Also wakes it from deep sleep."),
        ("shake", "Shake it", ["dizzy"], "The critter gets dizzy for a few seconds."),
        ("shake-hard", "Shake it hard", ["fall"], "It falls over, lies there a beat, then gets back up: \"I'm okay!\""),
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
MIT licensed (see [LICENSE](LICENSE)).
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

There are three, from quickest to always there.

### 1. Walkie-talkie
"""]
    md.append(f"![Hold BOOT and talk]({md_img['walkie']})\n")
    md.append("""
* **Hold BOOT:** Talk while you hold it, let go when you're done.
  * Your words appear in your chat bubble as you speak.
  * Claude answers out loud from the keychain's own speaker, one sentence at
    a time, while the reply types itself out.
  * If Claude needs a tool, the critter takes out its laptop until it talks.
* **Holding is BOOT's only job:** A quick tap never starts anything. It
  wakes the screen, or stops a note that's recording.

### 2. Note-taking

For anything longer: a meeting, a lecture, a thought you want to ramble
through.
""")
    md.append(f"![Swipe up]({md_img['tray']}) ![Notetaker, ready]({md_img['notes-ready']}) ![Notetaker, recording]({md_img['notes-rec']})\n")
    md.append("""
* **Start:** Swipe up, tap Notetaker, then press Start.
* **Stop:** Press Stop, or tap BOOT.
  * It records until you stop it (2 hours at most).
* **Afterwards:** When the Mac syncs it, Claude adds a title, a summary,
  decisions and action items above the full transcript.
  * Only notes get summaries. The always-on recorder never does.

### 3. Always-on
""")
    md.append(f"![Always-on recording]({md_img['always-on']}) ![Turn it on with PWR]({md_img['pwr']})\n")
    md.append("""
* **On and off:** Press PWR.
* **While it's on:** A thin green ring runs around the edge of the screen,
  with "Always-on recording" in green at the top, whenever the screen is
  on. With it off, there's no ring.
  * Other rings (asking, notes) sit just inside the green one, so you can
    always see both.
* **What it keeps:** Only stretches where people are talking, in files up to
  5 minutes long. They land in that day's Daily note.
* **Asleep on battery:** It doesn't record.

## Wake word
""")
    md.append(f"![Hey Muse]({md_img['asking']})\n")
    md.append("""
> **Only works when plugged in.** On battery it doesn't listen for the word,
> to save power. Hold BOOT instead.

* **Say "Hey Muse", then your question:** A short pause sends it. You get
  the same answer as the walkie-talkie.
* **Private by design:** The word is recognized on the keychain itself, so
  nothing leaves it until it hears "Hey Muse".

## Other gestures

""")
    for g, label, mocks, text in section_rows():
        md.append(f"* **{label}:** {text}\n  " + " ".join(f"![{label}]({md_img[m]})" for m in mocks) + "\n")
    md.append(f"""
### The status line

![Status line]({md_img['status']})

* **What it shows:** Battery, Wi-Fi, and how many files are waiting to sync.
* **When:** For a few seconds whenever it wakes up: a tap, a double-tap,
  picking it up, or BOOT.

### Settings

![Settings]({md_img['settings']})

* **Swipe up, then Settings:** A status screen with battery, Wi-Fi, the Mac
  bridge, files waiting to sync and always-on.
  * It updates every second while it's open. Swipe down to close it.

## Buttons and gestures

| Do this | It does |
|---|---|
| Hold BOOT, talk, let go | **Walkie-talkie:** ask Claude |
| Tap BOOT | Wakes it, or stops a note that's recording |
| Say "Hey Muse", then talk | **Wake word:** ask Claude (plugged in only) |
| Swipe up, Notetaker, Start | **Note-taking** |
| Press PWR | **Always-on** recording on or off |
| Hold PWR several seconds | Power off |
| Tap the screen, double-tap the case, or pick it up | Wakes it and shows the status line |
| Swipe down | **Chat:** your latest exchange, scroll up for older ones |
| Swipe up | **Tray:** Notetaker and Settings |
| Swipe up in the chat, or drag up from the small critter | Closes the chat |
| Swipe down on Notetaker or Settings | Closes it |

Sheets follow your finger and spring open or shut when you let go.

## The critters and their poses

Pick one with `CONFIG_PUFFS_SPRITE_SET`: **Tansy** the fox, **Flurry** the
snowman or **Juniper** the reindeer. All three have the same poses.

| Pose | | When you see it |
|---|---|---|
""")
    for st, label, text in POSES:
        md.append(f"| {label} | ![{label}]({md_img['tansy-' + st]}) | {text} |\n")
    if "tansy-sleep8" in md_img:
        md.append(f"\n![8-color doze]({md_img['tansy-sleep8']})\n\nWhile dozing, the screen drops to 8 colors to save power and the critter switches to a dithered picture.\n")
    md.append("""
When it's talking, its mouth moves.

## Power and sleep

* **Plugged in:**
  * Never sleeps deeply.
  * Dozes after 2 minutes (dim, 8 colors).
  * Screen off after 10 more minutes.
* **On battery:**
  * Dozes after 2 minutes.
  * Deep sleep after 1 more minute: almost no power.
* **Waking up:**
  * BOOT, a screen tap or picking it up wakes it in a second or two.
  * Each time it wakes, the z's fade, it shakes its head and waves at you.
  * Every 5 minutes it checks for a quarter second whether it's been
    plugged in.
  * Motion is watched by the motion chip itself, not the main processor.

## On your Mac

Two small Python programs in `companion/`:

* **puffs_sync.py:** Collects recordings over Wi-Fi when the keychain is
  plugged in, transcribes them with whisper.cpp, and writes Markdown.
* **puffs_bridge.py:** Answers quick asks.
  * Captions, transcript, Claude, and the voice (macOS voices, played on the
    keychain's speaker).
  * The weather (Apple Weather via a Shortcut called "Puffs Weather") and
    today's suggestion (`Today.md` in the vault).
  * Mac jobs started with `puffs_bridge.py run -- <command>`, which show the
    working pose and ping when done.

### What you can ask it to do

* **Your notes:** "What did Dana say about Friday?" It searches and reads
  your vault, past conversations included.
  * "Add that to my trip notes" adds to a note, or updates it and keeps
    the rest.
* **Lists:** "Add a Lego set to the Christmas list."
* **Email drafts:** "Draft a reply to Dana saying Friday works."
  * Ask for changes and it revises the same draft, so there's only ever
    one version.
  * Drafts land in the vault, and in Fastmail's Drafts folder if you set
    that up. Nothing is ever sent.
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
| `Notes/<date time> <title>.md` | Each note: summary, decisions, action items, transcript |
| `Daily/<date>.md` | Always-on transcripts by time, plus links to that day's notes |
| `Conversations/<date>.md` | Every quick ask: your question and Claude's answer |
| `Log.md` | One line per thing done, and Mac jobs starting and finishing |
| `Today.md` | The suggestion shown on the keychain (you or your morning brief write it) |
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
  `firmware/config/secrets.cfg` (ignored) and a pre-commit check blocks leaks.

""")
    md.append(HARDWARE.replace("{PARTS}", parts_table()).replace("{REPO}", REPO))
    md.append("""
## Not done yet

* **Later:** Camera, the yes/no card in real use, routing "add to my list"
  into specific lists, and a hi-fi (path-traced) critter.
* **Hardware:** None of this has run on the real board yet. The first test
  is the day-one self-test (`./flash.sh 0`).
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
            tokens = [t for t in tokens if not (t[0] == "p" and t[1].startswith("While dozing"))]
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
                body.append(f'<div class="doze"><img src="{s8}" alt="8-color doze"><p class="lede">While dozing, the screen drops to 8 colors to save power, and the critter switches to a dithered picture.</p></div>')
        alt = ' class="alt"' if title in ("The critters and their poses", "Wake word", "Power and sleep", "Privacy", "Putting it together", "How it talks to Claude") else ""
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
            'MIT licensed. <a href="https://github.com/TrainUndrwater/puffs-keychain">Source on GitHub</a>.</div></footer></body></html>\n')


if __name__ == "__main__":
    build()
