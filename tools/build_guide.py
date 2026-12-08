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

A plain-language guide to everything the keychain and the Mac side can do.
[guide.html](guide.html) is the same guide with every critter pose animated;
the pictures here live in [guide-images/](guide-images/). For flashing, see
[FLASHING.md](FLASHING.md); for build milestones, [MILESTONES.md](MILESTONES.md).

This file, guide.html and the repo's README are built by
`python3 tools/build_guide.py`. Edit the text there
and rebuild whenever a feature changes.
"""


README = """# Puffs: a privacy-first pocket pal

A DIY take on an always-listening AI keychain, like Meta's Muse, where
**everything stays yours**. The keychain records to its own microSD card.
Your Mac collects the audio over your home Wi-Fi, transcribes it locally
with whisper.cpp, and writes Markdown (straight into Obsidian if you like).
No cloud for your audio. Only text goes to Claude: the questions you ask,
and your meeting notes so Claude can summarize them.

Hold the button to talk to Claude. Your Mac turns your voice into text,
asks Claude, and the answer plays from the keychain's own speaker.

A small fuzzy critter lives on the round screen and shows what's
happening: listening, thinking, taking notes, working on your Mac, or
dozing off. Pick one of three:

| Tansy the fox | Flurry the snowman | Juniper the reindeer |
|:---:|:---:|:---:|
| ![Tansy](docs/guide-images/tansy-idle.webp) | ![Flurry](docs/guide-images/flurry-idle.webp) | ![Juniper](docs/guide-images/juniper-idle.webp) |

## How it works

| Walkie-talkie | Note-taking | Always-on |
|:---:|:---:|:---:|
| ![Hold BOOT and talk](docs/guide-images/live.jpg) | ![Notetaker](docs/guide-images/notes-rec.jpg) | ![Always-on recording](docs/guide-images/always-on.jpg) |
| Hold BOOT, ask, let go. Claude answers out loud while the reply types itself out. | Swipe up, tap Notetaker, press Start. Claude adds a summary and action items. | Press PWR. It keeps only the stretches where people talk, with a green ring while it's on. |

Plugged in, you can also just say **"Hey Muse"** and ask.

**[Read the full guide](docs/GUIDE.md)** for every gesture, pose and
setting, and for what lands in your vault.

## Hardware

* Waveshare ESP32-S3-Touch-AMOLED-1.75-B: a 1.75" round 466x466 AMOLED,
  two mics, a speaker, microSD and a case.
* A 3.7 V 320 mAh LiPo with an MX1.25 plug.
* A microSD card of 32 GB or less.

## What's in the repo

| Folder | What's in it |
|---|---|
| `firmware/` | ESP-IDF firmware for the board, built in milestones 0 to 6 |
| `companion/` | Mac scripts: collect and transcribe recordings, and the talk-to-Claude bridge |
| `avatar/` | The critters' sprite sheets and the page that renders them |
| `docs/FLASHING.md` | **Start here:** Mac setup, flashing, day-one hardware test |
| `docs/GUIDE.md` | Everything it does, with pictures |
| `docs/MILESTONES.md` | What each milestone does, controls, design notes |

## Quick start

```bash
. ~/esp/esp-idf/export.sh     # after the one-time setup in docs/FLASHING.md
cd firmware
./flash.sh 0                  # day-one self-test
```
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
        make().save(Path("/tmp") / f"guide-{key}.png")   # full size, for review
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

Puffs is a privacy-first pocket pal: a round-screen keychain with a fuzzy
critter on it. Ask it things out loud, have it take notes, or let it listen
all day, and everything ends up as Markdown on your Mac. Speech becomes text
on your own Mac (whisper.cpp). The only cloud service is Anthropic (Claude),
and it only ever gets text.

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
    today's suggestion (`Puffs/Today.md`).
  * Mac jobs started with `puffs_bridge.py run -- <command>`, which show the
    working pose and ping when done.

### What lands in your vault (under `Puffs/`)

| File | What's in it |
|---|---|
| `Notes/<date time> <title>.md` | Each note: summary, decisions, action items, transcript |
| `Daily/<date>.md` | Always-on transcripts by time, plus links to that day's notes |
| `Conversations/<date>.md` | Every quick ask: your question and Claude's answer |
| `Log.md` | One line per thing done, and Mac jobs starting and finishing |
| `Today.md` | The suggestion shown on the keychain (you or your morning brief write it) |

Original audio is kept in `~/Puffs/audio`.

## Privacy

* **Speech:** Becomes text on your Mac. No cloud speech services.
* **Claude (Anthropic):** Gets text only, meaning questions and transcripts
  to summarize.
* **Wake word:** Runs on the keychain. Nothing leaves until it hears "Hey Muse".
* **Git:** No keys, Wi-Fi passwords or personal details. Secrets live in
  `firmware/config/secrets.cfg` (ignored) and a pre-commit check blocks leaks.

## Not done yet

* **Later:** Camera, the yes/no card in real use, routing "add to my list"
  into specific lists, and a hi-fi (path-traced) critter.
* **Hardware:** None of this has run on the real board yet. The first test
  is the day-one self-test (`./flash.sh 0`).
""")
    (DOCS / "GUIDE.md").write_text("".join(md))

    # ---------- README.md: the same guide, so the repo's front page explains it
    (ROOT / "README.md").write_text(README)

    # ---------- HTML (same text, pictures written into the page)
    page = md_to_html("".join(md), data)
    (DOCS / "guide.html").write_text(page)
    print(f"GUIDE.md, guide.html ({(DOCS / 'guide.html').stat().st_size / 1e6:.1f} MB), {len(data)} pictures")


# ------------------------------------------------------------ tiny Markdown -> HTML for this guide

CSS = """
:root { --bg:#14110f; --card:#1f1b18; --ink:#f3ede4; --muted:#bdb3a6; --accent:#f08a3c; --line:#3a332d; --green:#34d36b; }
* { box-sizing:border-box; }
body { margin:0; background:var(--bg); color:var(--ink); font:17px/1.55 -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif; }
main { max-width:980px; margin:0 auto; padding:40px 24px 80px; }
h1 { font-size:40px; margin:0 0 4px; } h2 { margin:48px 0 12px; font-size:26px; border-top:1px solid var(--line); padding-top:28px; }
h3 { margin:28px 0 8px; font-size:21px; }
a { color:var(--accent); } code { background:#2a2420; padding:1px 6px; border-radius:6px; font-size:15px; }
table { border-collapse:collapse; width:100%; margin:8px 0 16px; background:var(--card); border-radius:12px; overflow:hidden; }
th, td { text-align:left; padding:10px 14px; border-bottom:1px solid var(--line); vertical-align:middle; }
th { color:var(--muted); font-weight:600; font-size:14px; text-transform:uppercase; letter-spacing:.04em; }
td img { border-radius:50%; background:#000; width:110px; height:110px; }
li { margin:4px 0; } li ul { margin:4px 0; }
.shots { display:flex; flex-wrap:wrap; gap:18px; align-items:center; margin:12px 0; }
.shots img { width:240px; height:auto; border-radius:50%; background:#000; box-shadow:0 0 0 5px #3a332d; }
.shots img.device { border-radius:24px; width:300px; box-shadow:none; }
.shots .arrow { color:var(--muted); font-size:28px; }
blockquote { margin:12px 0; padding:12px 18px; border-left:5px solid var(--green); background:var(--card); border-radius:10px; }
blockquote p { margin:0; }
.row { display:grid; grid-template-columns:150px 200px 1fr; gap:18px; align-items:center; background:var(--card); border-radius:16px; padding:14px 18px; margin:12px 0; }
.row .g { text-align:center; } .row .g b { display:block; margin-top:2px; }
.row p { margin:0; color:var(--muted); }
.row > img { width:190px; border-radius:50%; background:#000; }
.pick { display:flex; gap:8px; margin:16px 0 20px; }
.pick label { background:var(--card); border:1px solid var(--line); border-radius:999px; padding:8px 18px; cursor:pointer; }
.critters input { position:absolute; opacity:0; }
#c-tansy:checked ~ .pick label[for=c-tansy], #c-flurry:checked ~ .pick label[for=c-flurry], #c-juniper:checked ~ .pick label[for=c-juniper] { background:var(--accent); color:#1a120b; font-weight:600; border-color:var(--accent); }
.poses { display:grid; grid-template-columns:repeat(auto-fill, minmax(200px, 1fr)); gap:16px; }
.pose { margin:0; background:var(--card); border-radius:16px; padding:16px; text-align:center; }
.pose img { border-radius:50%; background:#000; width:150px; height:150px; display:none; }
.pose figcaption b { display:block; font-size:18px; margin-top:8px; } .pose span { color:var(--muted); font-size:15px; }
#c-tansy:checked ~ .poses img.tansy, #c-flurry:checked ~ .poses img.flurry, #c-juniper:checked ~ .poses img.juniper { display:inline; }
@media (max-width:720px) { .row { grid-template-columns:1fr; text-align:center; } }
"""


def inline(s: str, data) -> str:
    s = html.escape(s, quote=False)
    s = re.sub(r"`([^`]+)`", r"<code>\1</code>", s)
    s = re.sub(r"\*\*([^*]+)\*\*", r"<b>\1</b>", s)
    s = re.sub(r"\[([^\]]+)\]\(([^)]+)\)", r'<a href="\2">\1</a>', s)
    return s


def md_to_html(md: str, data) -> str:
    def img_html(alt, path):
        key = Path(path).stem
        cls = ' class="device"' if key in ("walkie", "pwr") else ""
        return f'<img{cls} src="{data[key]}" alt="{html.escape(alt)}">'

    out, lines, i = [], md.split("\n"), 0
    in_poses = False
    while i < len(lines):
        ln = lines[i]
        if not ln.strip():
            i += 1
            continue
        if len(out) == 2 and not ln.startswith("#"):
            # the Markdown preamble is about the files; the page has its own lead line
            i += 1
            continue
        m = re.match(r"(#+) (.*)", ln)
        if m:
            n = len(m.group(1))
            out.append(f"<h{n}>{inline(m.group(2), data)}</h{n}>")
            if n == 1:
                out.append('<p style="color:var(--muted);font-size:19px">Everything the keychain and its Mac companion can do, in plain language.</p>')
            i += 1
            continue
        if ln.startswith("| Pose |"):
            # the pose table becomes a picker with every critter animated
            i += 2
            rows = []
            while i < len(lines) and lines[i].startswith("|"):
                cells = [c.strip() for c in lines[i].strip("|").split("|")]
                st = re.search(r"tansy-(\w+)", cells[1]).group(1)
                rows.append((st, cells[0], cells[2]))
                i += 1
            o = ['<div class="critters">']
            for k, (name, label) in enumerate(CHARACTERS):
                o.append(f'<input type="radio" name="critter" id="c-{name}"{" checked" if k == 0 else ""}>')
            o.append('<div class="pick">' + "".join(f'<label for="c-{n}">{l}</label>' for n, l in CHARACTERS) + "</div>")
            o.append('<div class="poses">')
            for st, label, text in rows:
                imgs = "".join(f'<img class="{n}" src="{data[n + "-" + st]}" alt="{label}">' for n, _ in CHARACTERS)
                o.append(f'<figure class="pose">{imgs}<figcaption><b>{label}</b><span>{inline(text, data)}</span></figcaption></figure>')
            o.append("</div></div>")
            out.append("".join(o))
            continue
        if ln.startswith("|"):
            rows = []
            while i < len(lines) and lines[i].startswith("|"):
                rows.append([c.strip() for c in lines[i].strip("|").split("|")])
                i += 1
            t = ["<table><tr>" + "".join(f"<th>{inline(c, data)}</th>" for c in rows[0]) + "</tr>"]
            for r in rows[2:]:
                t.append("<tr>" + "".join(f"<td>{inline(c, data)}</td>" for c in r) + "</tr>")
            out.append("".join(t) + "</table>")
            continue
        if ln.startswith("!["):
            imgs = re.findall(r"!\[([^\]]*)\]\(([^)]+)\)", ln)
            sep = '<span class="arrow">&rarr;</span>' if len(imgs) > 1 and "tray" in imgs[0][1] else ""
            out.append('<div class="shots">' + sep.join(img_html(a, p) for a, p in imgs) + "</div>")
            i += 1
            continue
        if ln.startswith(">"):
            body = []
            while i < len(lines) and lines[i].startswith(">"):
                body.append(lines[i].lstrip("> ").rstrip())
                i += 1
            out.append(f"<blockquote><p>{inline(' '.join(body), data)}</p></blockquote>")
            continue
        if re.match(r"\d+\. |\* ", ln):
            # nested bullets: "* " at indent 0 or 2, continuation lines indented
            items = []   # (level, text, [images])
            while i < len(lines) and (re.match(r"\s*(\* |\d+\. )", lines[i]) or (lines[i].startswith("  ") and lines[i].strip())):
                cur = lines[i]
                m2 = re.match(r"(\s*)(\* |\d+\. )(.*)", cur)
                if m2:
                    items.append([len(m2.group(1)) // 2, m2.group(3), []])
                elif cur.strip().startswith("!["):
                    items[-1][2] += re.findall(r"!\[([^\]]*)\]\(([^)]+)\)", cur)
                else:
                    items[-1][1] += " " + cur.strip()
                i += 1
                while i < len(lines) and not lines[i].strip() and i + 1 < len(lines) and lines[i + 1].startswith("  ![" ):
                    i += 1
            if items and items[0][2]:
                # gesture rows: diagram on the left, screen and words on the right
                rows = {r[1]: r for r in section_rows()}
                for _, text, imgs in items:
                    lab = re.match(r"\*\*(.+?):\*\* (.*)", text)
                    g = rows[lab.group(1)][0]
                    out.append(f'<div class="row"><div class="g">{G[g]}<b>{html.escape(lab.group(1))}</b></div>'
                               + "".join(img_html(a, p) for a, p in imgs)
                               + f'<p>{inline(lab.group(2), data)}</p></div>')
                continue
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
            out.append("".join(o))
            continue
        para = [ln.strip()]
        i += 1
        while i < len(lines) and lines[i].strip() and not re.match(r"(#|\||!\[|\* |>|\d+\. )", lines[i]):
            para.append(lines[i].strip())
            i += 1
        out.append(f"<p>{inline(' '.join(para), data)}</p>")
    return ('<!DOCTYPE html>\n<html lang="en"><head><meta charset="utf-8">'
            '<meta name="viewport" content="width=device-width, initial-scale=1">'
            "<title>Puffs: what it does</title>"
            '<meta name="claude:search" content="A feature guide for a round-screen keychain companion with a fuzzy animated critter. '
            'It shows each way to talk to it, every gesture next to the screen it leads to, and every pose for three critters. '
            'Dark pages with round screen mockups, like a gadget user manual.">'
            f"<style>{CSS}</style></head><body><main>"
            + "\n".join(out) + "</main></body></html>\n")


if __name__ == "__main__":
    build()
