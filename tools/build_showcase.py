#!/usr/bin/env python3
"""Build guide.html: the Puffs Keychain showcase page, laid out like an Apple
product page (owner, 10 Dec): a short title, then Software, Music (13 Dec),
Device and How it works as dense grids of tiles (one big picture and a few words each), then
Getting started (install steps and the specs table). docs/GUIDE.md stays the
full text manual.

    python3 tools/build_showcase.py --pals PALS.json --shots DIR [--out FILE]

Every picture is written into the page, so it's one file that opens anywhere.
--pals is a JSON list of {"name", "file", "line"} for "Meet the pals" (the first
three are used); --shots is a folder of keychain screenshots (466 x 466) named
like the SHOTS keys below; a missing one falls back to the drawn picture in
docs/guide-images/. No third-party Python packages needed.

Numbers that haven't been measured yet (battery life, soak-test counts) live in
MEASURED below; leave a value as None and the tile says it's being measured.
"""
import argparse
import base64
import html
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DOCS = ROOT / "docs"
IMG = DOCS / "guide-images"

# screenshot name -> the drawn stand-in in docs/guide-images/
SHOTS = {
    "listening": "listening.jpg", "chat": "chat.jpg", "weather": None, "watching": "watch-card.jpg",
    "apps": "apps.jpg", "settings": "settings.jpg", "home": "home.jpg", "draft": "draft-talk.jpg",
    "alerts": None, "memory": None, "jobs": None,
    "music-now": None, "music-speakers": None, "music-recent": None, "music-controls": None,
}
# The Music screens' covers are public-domain paintings from The Metropolitan
# Museum of Art's Open Access collection (CC0): Hokusai, "Under the Wave off
# Kanagawa"; Van Gogh, "Wheat Field with Cypresses"; Monet, "Bridge over a Pond
# of Water Lilies".
# Fill these in from real runs only (never guess). None = "being measured".
# Until it's measured: 1.2 Wh / roughly 0.25-0.3 W mostly dozing with the wake word on.
BATTERY_ESTIMATE = "~4 hrs"
MEASURED = {
    "battery_hours": None,   # e.g. "about 6 hours" of normal use
    "tests": "21",           # regression tests on the real keychain, 21/21 passing (General Firmware, 10 Dec)
    "soak": "365-step",      # seeded chaos soak on the final build (~12 min; never say "hours")
    "soak_line": "132 button presses, 177 swipes, 127 questions, 4 Wi-Fi drops and 16 Mac dropouts. Zero crashes.",
}
# Product photos (Waveshare's and the Amazon listing's own shots), prepared by
# tools/prep_product_photos.py into docs/guide-images/ and written into the page
# like every other picture. A missing one falls back to a drawn screen.
PHOTO = {
    "front": IMG / "device-front.webp",    # the cased board, straight on, glass blacked out (the hero)
    "angle": IMG / "device-angle.webp",    # the cased board at an angle
    "battery": IMG / "battery.webp",
    "haptic": IMG / "haptic.webp",       # SparkFun's own product photo (sparkfun.com/products/17590)
    "speaker": IMG / "speaker.webp",     # PUI Audio's own product render (puiaudio.com)
}
# Optional upgrades (owner 12-19): name, line, link, store, price, photo key
UPGRADES = [
    ("SparkFun Qwiic Haptic Driver (DA7280)", "A tiny buzz motor so you feel every tap. Plugs into the board’s header with a Qwiic jumper cable.",
     "https://www.sparkfun.com/products/17590", "SparkFun", "($17)", "haptic"),
    ("PUI Audio ASE02008MS-LW100-R speaker", "A fuller, less tinny voice. Same 8 Ω as the built-in speaker, so it splices onto the same two wires.",
     "https://www.digikey.com/en/products/detail/pui-audio-inc/ASE02008MS-LW100-R/14553831", "DigiKey", "", "speaker"),
]
BUY = [
    ("Waveshare ESP32-S3 1.75″ round AMOLED, with case", "Includes screen, chip, 2 microphones, speaker, and battery charger.",
     "https://www.amazon.com/dp/B0F7XTJ7JW", "($53)", "angle"),
    ("EEMB 320 mAh LiPo battery (LP402535, MX1.25 plug)", "Clips inside the case. Check the plug’s polarity first.",
     "https://www.amazon.com/dp/B08215N9R8", "($10)", "battery"),
    ("SanDisk 32 GB microSD card", "Holds the pals and your chat history.",
     "https://www.amazon.com/dp/B00M55C0NS", "($22)", None),
]
MIME = {".png": "image/png", ".jpg": "image/jpeg", ".jpeg": "image/jpeg", ".webp": "image/webp", ".gif": "image/gif"}
e = html.escape


def data_uri(path) -> str:
    p = Path(path)
    return f"data:{MIME[p.suffix.lower()]};base64," + base64.b64encode(p.read_bytes()).decode()


def shot(name, shots_dir):
    if shots_dir:
        for ext in (".webp", ".png", ".jpg"):
            p = Path(shots_dir) / f"{name}{ext}"
            if p.exists():
                return data_uri(p)
    if SHOTS.get(name) and (IMG / SHOTS[name]).exists():
        return data_uri(IMG / SHOTS[name])
    return ""


def photo(key):
    p = PHOTO[key]
    return data_uri(p) if p.exists() else ""


def screen(src, alt, cls=""):
    """A round keychain screen."""
    return f'<div class="screen {cls}"><img src="{src}" alt="{e(alt)}"></div>' if src else ""


def bubbles(rows):
    """A small drawn chat: rows of ("me" | "p" | "n", text)."""
    out = "".join(f'<div class="note">{e(t)}</div>' if w == "n" else f'<div class="b {w}">{e(t)}</div>'
                  for w, t in rows)
    return f'<div class="screen drawn"><div class="chat">{out}</div></div>'


ICON_MAC = ('<svg viewBox="0 0 120 80" class="icon" aria-hidden="true"><rect x="18" y="6" width="84" height="56" rx="6" '
            'fill="none" stroke="currentColor" stroke-width="5"/><path d="M6 68h108l-6 8H12z" fill="currentColor"/>'
            '<circle cx="48" cy="34" r="4" fill="#0a84ff"/><circle cx="60" cy="34" r="4" fill="#0a84ff" opacity=".6"/>'
            '<circle cx="72" cy="34" r="4" fill="#0a84ff" opacity=".3"/></svg>')
ICON_LOCK = ('<svg viewBox="0 0 80 96" class="icon" aria-hidden="true"><path d="M20 40V28a20 20 0 0 1 40 0v12" fill="none" '
             'stroke="currentColor" stroke-width="7"/><rect x="8" y="40" width="64" height="50" rx="10" fill="currentColor"/>'
             '<circle cx="40" cy="62" r="6" fill="#fff"/><rect x="37" y="62" width="6" height="14" rx="3" fill="#fff"/></svg>')
ICON_CODE = ('<svg viewBox="0 0 100 70" class="icon" aria-hidden="true"><path d="M30 12 8 35l22 23M70 12l22 23-22 23M58 6 42 64" '
             'fill="none" stroke="currentColor" stroke-width="7" stroke-linecap="round" stroke-linejoin="round"/></svg>')


# The Mac menu bar app (PuffsBar, mac/), drawn in HTML for the "Puffs for Mac" band under the hero.
# Same rows as the real menu (mac/README.md); owner OK'd this mockup 18 Dec 9:25 AM.
MAC_ICONS = {
 'cam': ('#ff2d92', '<rect x="2.5" y="6" width="14" height="12" rx="2.5"/><path d="M16.5 10.5l5-3v9l-5-3z"/>'),
 'mail': ('#0a84ff', '<rect x="2.5" y="5" width="19" height="14" rx="2"/><path d="M3 6.5l9 6.5 9-6.5"/>'),
 'music': ('#ff9f0a', '<path d="M9 18V5l11-2v13"/><circle cx="6" cy="18" r="3"/><circle cx="17" cy="16" r="3"/>'),
 'jobs': ('#8e8e93', '<rect x="3" y="4" width="18" height="13" rx="2"/><path d="M8 21h8M12 17v4"/>'),
 'away': ('#30d158', '<circle cx="12" cy="12" r="9"/><path d="M3 12h18M12 3c3 3 3 15 0 18M12 3c-3 3-3 15 0 18"/>'),
 'voice': ('#bf5af2', '<rect x="9" y="2.5" width="6" height="11" rx="3"/><path d="M5.5 11a6.5 6.5 0 0013 0M12 17.5V21"/>'),
}


def mac_icon(k):
    c, p = MAC_ICONS[k]
    return (f'<span class="mi" style="background:{c}"><svg viewBox="0 0 24 24" fill="none" stroke="#fff" stroke-width="2" '
            f'stroke-linecap="round" stroke-linejoin="round">{p}</svg></span>')


def mac_row(k, title, sub, on=True, extra=""):
    sw = "" if on is None else f'<i class="sw{" on" if on else ""}"></i>'
    return f'<div class="mrow">{mac_icon(k)}<div class="mt"><b>{title}</b><span>{sub}</span></div>{extra}{sw}</div>'


def mac_menu():
    return ('<div class="menu" aria-label="The Puffs menu bar app"><div class="mh"><div class="paw">🐾</div><div><b>Puffs bridge</b>'
            '<span>Running since 6:42 AM · answering</span></div></div>'
            '<div class="mk">Keychain: seen 12 s ago · battery 78%</div><div class="mb"><i>Stop</i><i class="p">Restart</i></div>'
            '<div class="mg">FEATURES</div><div class="mbox">'
            + mac_row("cam", "Camera alerts", "4 cameras · last alert 4:12 PM", True, '<span class="chip">Pause 1 h</span>')
            + mac_row("mail", "Watching mail &amp; to-dos", "Every 15 min · drafts only")
            + mac_row("music", "Music (Sonos)", "7 rooms")
            + mac_row("jobs", "Mac jobs", "Notes, calendar, web search")
            + mac_row("away", "Away access", "Reach Puffs off home Wi-Fi", False)
            + '</div><div class="mg">VOICE</div><div class="mbox">'
            + mac_row("voice", "Kokoro", "Chatterbox loaded · 3.1 GB", None, '<span class="chip">Free memory</span>')
            + '</div><div class="mf"><span>Open log</span><span>Open settings file</span><span>Quit</span></div></div>')


MAC_CSS = """
.mac { background:#000; color:#f5f5f7; text-align:center; padding:96px 24px 0; overflow:hidden; border-top:0; }
.mac .eyebrow { color:#ff9f0a; }
.mac h2 { font-size:clamp(48px, 8vw, 96px); letter-spacing:-.035em; line-height:1; }
.mac .lede { margin:18px auto 0; color:#a1a1a6; font-size:clamp(19px, 2.4vw, 24px); max-width:640px; }
.desk { position:relative; max-width:980px; height:700px; margin:56px auto 0; border-radius:28px 28px 0 0; overflow:hidden;
        background:radial-gradient(120% 90% at 20% 10%, #5b4a8a 0%, #2c3360 45%, #10142a 100%); text-align:left; }
.desk .bar { height:34px; background:rgba(20,20,30,.55); backdrop-filter:blur(20px); display:flex; justify-content:flex-end; align-items:center;
             gap:22px; padding:0 20px; font-size:14px; color:#fff; }
.desk .bar .pf { background:rgba(255,255,255,.22); border-radius:6px; padding:3px 10px; display:flex; gap:7px; align-items:center; font-weight:600; }
.desk .bar .pf:before { content:""; width:9px; height:9px; border-radius:50%; background:#30d158; box-shadow:0 0 8px #30d158; }
.menu { position:absolute; right:90px; top:48px; width:380px; zoom:1.22; background:rgba(246,246,248,.96); color:#1d1d1f; border-radius:16px; padding:16px;
        box-shadow:0 30px 80px rgba(0,0,0,.55), 0 0 0 .5px rgba(0,0,0,.25); font-size:13px; animation:drop 1s .3s both cubic-bezier(.2,.8,.2,1); }
@keyframes drop { from { opacity:0; transform:translateY(-14px) scale(.97); } to { opacity:1; transform:none; } }
.mh { display:flex; gap:12px; align-items:center; }
.mh .paw { width:42px; height:42px; border-radius:50%; background:#ffd9a8; display:grid; place-items:center; font-size:22px; }
.mh b { display:block; font-size:16px; }
.mh span { color:#6e6e73; } .mh span:before { content:"● "; color:#30d158; }
.mk { color:#6e6e73; margin:10px 0 12px; }
.mb { display:grid; grid-template-columns:1fr 1fr; gap:8px; }
.mb i { font-style:normal; text-align:center; padding:7px; border-radius:8px; border:1px solid #d2d2d7; background:#fff; font-weight:500; }
.mb i.p { background:#0a84ff; border-color:#0a84ff; color:#fff; }
.mg { font-size:11px; font-weight:600; color:#8e8e93; letter-spacing:.04em; margin:14px 0 6px 4px; }
.mbox { background:#fff; border-radius:10px; }
.mrow { display:flex; align-items:center; gap:10px; padding:8px 10px; }
.mrow + .mrow { border-top:1px solid #ececf0; }
.mi { width:26px; height:26px; border-radius:7px; display:grid; place-items:center; flex:none; }
.mi svg { width:16px; height:16px; }
.mt { flex:1; } .mt b { display:block; font-weight:500; font-size:13px; } .mt span { color:#8e8e93; font-size:12px; }
.sw { width:34px; height:20px; border-radius:10px; background:#d2d2d7; position:relative; flex:none; }
.sw:after { content:""; position:absolute; left:2px; top:2px; width:16px; height:16px; border-radius:50%; background:#fff; box-shadow:0 1px 2px rgba(0,0,0,.3); }
.sw.on { background:#34c759; } .sw.on:after { left:16px; }
.chip { font-size:11px; border:1px solid #d2d2d7; border-radius:6px; padding:2px 7px; margin-right:6px; white-space:nowrap; }
.mf { display:flex; justify-content:space-between; color:#0a84ff; margin-top:12px; padding:0 4px; }
.kc { position:absolute; left:110px; top:170px; width:290px; }
.kc .screen { box-shadow:0 0 0 16px #1c1c1e, 0 0 0 18px #48484a, 0 40px 80px rgba(0,0,0,.6); }
.macfacts { display:grid; grid-template-columns:repeat(3, 1fr); gap:20px; max-width:980px; margin:0 auto; padding:40px 0 88px; text-align:left; }
.macfacts p { margin:0; color:#a1a1a6; font-size:17px; line-height:1.42; } .macfacts b { color:#f5f5f7; }
@media (max-width:820px) { .parts.even { grid-template-columns:1fr; } .desk { height:640px; } .menu { right:50%; margin-right:-165px; width:330px; zoom:1; } .kc { display:none; }
  .macfacts { grid-template-columns:1fr; } }
.mac + section { border-top:0; }
.parts.even { grid-template-columns:1fr 1fr; }
.upg { margin:44px 0 16px; }
.buylist li b i { font-style:normal; font-weight:500; color:#6e6e73; font-size:14px; margin-left:6px; }
.setup-note { color:#6e6e73; font-size:13px; margin:28px 0 0; }
"""


def tile(visual, text, cls=""):
    return f'<div class="tile {cls}"><div class="vis">{visual}</div><p>{text}</p></div>'


def big(word, sub=""):
    return f'<div class="big"><b>{word}</b>{f"<span>{sub}</span>" if sub else ""}</div>'


def page(pals, shots_dir) -> str:
    s = lambda n: shot(n, shots_dir)
    sharp = lambda n: next((data_uri(p) for ext in (".webp", ".png")
                            for p in [Path(shots_dir or "/nonexistent") / f"{n}{ext}"] if p.exists()), "")
    pals = pals[:3]
    kid = pals[1] if len(pals) > 1 else pals[0]
    m = MEASURED
    incog = f'<img class="glyph" src="{data_uri(IMG / "incognito.png")}" alt="">' if (IMG / "incognito.png").exists() else ""

    software = "".join([
        tile(screen(s("listening"), "Listening"),
             "<b>Just ask.</b> Press the side button or say “Hey Puff”, and it answers out loud."),
        tile(screen(s("memory"), "Saved to memory") or
             bubbles([("me", "Remember I like my coffee black."), ("p", "Got it. Black, no fuss."), ("n", "Saved to memory")]),
             "<b>Learns as you use it.</b> Tell it once and it remembers."),
        tile(screen(s("alerts"), "The Alerts list") or '<div class="badge">2</div>',
             "<b>Tells you what needs your attention.</b> Important emails, invites &amp; to-dos wait behind a small orange badge. "
             "Accept or decline an invite with a tap."),
        tile(screen(s("draft"), "An email draft"),
             "<b>Writes your emails.</b> In your style, saved as a draft. Edit it by voice right on the keychain, then send it yourself."),
        tile(screen(s("jobs"), "A Mac job, working on it") or ICON_MAC + '<div class="pill">Working on it…</div>',
             "<b>Sends big jobs to your Mac.</b> Research and plans run in the background."),
        tile(screen(s("weather"), "Weather card"),
             "<b>The forecast, at a glance.</b> Hourly &amp; five-day preview."),
        tile(f'<div class="pill dark">{incog}Silent</div>',
             "<b>Silent.</b> One tap turns off chimes &amp; spoken replies."),
        tile('<div class="screen dot"><i></i></div>',
             "<b>Naps, but still listens.</b> It dozes when you put it down and wakes when you need it."),
        tile(screen(data_uri(kid["file"]), kid["name"]),
             "<b>Great with kids.</b> Playful, patient, and honest that it’s an AI."),
    ])

    cameras = "".join([
        tile(screen(s("cam-wake"), "A Nest camera alert, full screen"),
             "<b>Wakes up and shows you.</b> A short clip from your Nest camera plays full screen, with one line on what happened."),
        tile(screen(s("cam-card"), "The Alerts list with a camera alert"),
             "<b>Waits with your alerts.</b> Newest on top, and the thumbnail plays the clip. Tap it to see more."),
        tile(screen(s("cam-messages"), "A camera card in Messages"),
             "<b>Says what happened.</b> Claude looks at the clip: a car pulling in, a UPS driver at the door. It never guesses who a person is."),
        tile(screen(s("cam-told"), "Telling Puffs that was you"),
             "<b>Just tell it.</b> Say “that’s us” and it learns, so it won’t alert you next time. No wake-ups at night."),
    ])
    music = "".join([
        tile(screen(s("music-now"), "Now playing"),
             "<b>Now playing.</b> When music is on, raise the keychain to see the song and its cover."),
        tile(screen(s("music-speakers"), "The Speakers list"),
             "<b>Every room, any group.</b> Play in one room or group several, each with its own volume."),
        tile(screen(s("music-recent"), "Recently played"),
             "<b>Recently played.</b> Tap to start it again on the same speakers. Apple Music &amp; Spotify, side by side."),
        tile(screen(s("music-controls"), "Music controls"),
             "<b>Controls.</b> Play, skip, shuffle, repeat, and volume. Or just ask: “Hey Puff, play Debussy in the kitchen.”"),
    ])

    battery = m["battery_hours"] or "Battery life being measured"
    battery_big = m["battery_hours"] or BATTERY_ESTIMATE
    device_tiles = "".join([
        tile(big("$85", "three parts"), "<b>You’re the key.</b> No custom boards. No 3D printer."),
        tile(big("1.75″", "round AMOLED"), "<b>Bright round touchscreen.</b> 466 × 466."),
        tile(big("240", "MHz × 2 cores"), "<b>ESP32-S3.</b> Two 240 MHz cores, Wi-Fi &amp; 8 MB of memory."),
        tile(big(e(battery_big), "battery life (estimated)"), "<b>320 mAh battery.</b> Intelligent charging over USB-C."),
        tile(big("2 + 1", "mics &amp; speaker"), "<b>Hears you, talks back.</b> Two mics to hear you clearly, and a speaker to answer. Swap in the PUI speaker for a fuller voice."),
        tile(big("↑", "raise to wake"), "<b>Motion sensor.</b> Raise it and the pal wakes with a wave."),
    ])
    part_cards = "".join(
        f'<div class="part"><div class="ph{" board" if k == "angle" else ""}"><img src="{photo(k)}" alt="{e(n)}"></div>'
        f'<h3>{e(n.split(" (")[0].split(",")[0])}</h3><p>{e(d)}</p>'
        f'<a class="buy" href="{u}">Buy on Amazon<span>{e(p)}</span></a></div>' for n, d, u, p, k in BUY if k)
    upgrade_cards = "".join(
        f'<div class="part"><div class="ph"><img src="{photo(k)}" alt="{e(n)}"></div>'
        f'<h3>{e(n.split(" (")[0])}</h3><p>{e(d)}</p>'
        f'<a class="buy" href="{u}">Buy at {e(st)}{f"<span>{e(p)}</span>" if p else ""}</a></div>' for n, d, u, st, p, k in UPGRADES)
    upgrade_rows = "".join(f'<li><b>{e(n)} <i>optional</i></b><span>{e(p)}</span><a href="{u}">{e(st)} ›</a></li>'
                           for n, d, u, st, p, k in UPGRADES)
    buy_rows = "".join(f'<li><b>{e(n)}</b><span>{e(p)}</span><a href="{u}">Amazon ›</a></li>' for n, d, u, p, k in BUY)
    pal_cards = "".join(
        f'<figure class="pal">{screen(data_uri(p["file"]), p["name"])}'
        f'<figcaption><b>{e(p["name"])}</b><span>{e(p["line"])}</span></figcaption></figure>' for p in pals)

    if m["tests"] and m["soak"]:
        tested = ("<b>Tested hard.</b> Every build runs on a real Puffs Keychain over USB, pressing, swiping and talking "
                  f"like a person would. Plus a {e(m['soak'])} chaos monkey that hunts for what breaks. Zero crashes.")
        tested_big = big(e(m["tests"]), "automated regression tests")
    else:
        tested = ("<b>Tested hard.</b> Automated tests press the button, swipe, talk and drop the Wi-Fi like a person would, "
                  "in hundreds of random steps. Results coming soon.")
        tested_big = big("✓✓✓", "regression + chaos soak")
    how = "".join([
        tile('<div class="flow"><span class="g">Puffs Keychain</span><i>↓ your Wi-Fi</i><span class="g">Your Mac</span>'
             '<i>↓ text only</i><span>Claude</span></div>',
             "<b>Your voice stays private.</b> Speech becomes text on your own Mac. No recordings leave your house, "
             "and nothing goes to Meta."),
        tile(tested_big, tested),
        tile(ICON_CODE, "<b>Open source.</b> MIT licensed. Every line is in the repo."),
    ])

    steps = [
        ("Flash the keychain", "Plug it into your Mac over USB-C and flash the firmware."),
        ("Copy the pals", "Put the pal files on the microSD card and slide it in."),
        ("Start the Mac bridge", "Install it, add your Claude key, and it starts with your Mac."),
        ("Join Wi-Fi and say hi", "Pick your network on the keychain, press the side button and ask."),
    ]
    step_html = "".join(f'<li><span>{i}</span><b>{e(a)}</b><p>{e(b)}</p></li>' for i, (a, b) in enumerate(steps, 1))
    specs = [
        ("Display", "1.75-inch round AMOLED touchscreen, 466 × 466"),
        ("Chip", "ESP32-S3: two cores, Wi-Fi, 8 MB PSRAM"),
        ("Listening", "Two microphones; the wake word is heard on the keychain itself"),
        ("Sound", "Built-in speaker; voices are made on your Mac"),
        ("Music", "Sonos speakers, over your home Wi-Fi. No Sonos account"),
        ("Cameras", "Google Nest cameras through Google Home (Device Access, $5 once). Faces checked on your Mac"),
        ("Sensors", "Motion sensor: raise to wake"),
        ("Storage", "microSD (32 GB, FAT32) for pals and chat history"),
        ("Battery", f"320 mAh LiPo, USB-C charging, stops at 4.1 V. {battery}."),
        ("AI", "Claude, through the Mac bridge on your Mac"),
        ("Speech to text", "whisper.cpp, on your Mac"),
        ("Parts", "About $85: the Waveshare board and case (speaker built in), a battery and a microSD card"),
        ("License", "MIT"),
    ]
    spec_rows = "".join(f"<tr><th>{e(a)}</th><td>{e(b)}</td></tr>" for a, b in specs)
    controls = [
        ("Press the side button", "Start talking. Press again to send, or to cancel."),
        ("Say “Hey Puff”", "The same, hands-free (Settings › Sound › Wake word)."),
        ("Swipe down", "Open Chat: every conversation, newest at the bottom."),
        ("Swipe up", "Open Apps. In Chat, swipe up from the bottom to close it."),
        ("Swipe sideways", "In Music: Now playing, Controls, Speakers and Recent."),
        ("Raise it", "Wakes it, like a watch. If music is playing, it opens Now playing."),
        ("Swipe right", "Back one page. The page follows your finger; let go past a third to go back."),
        ("Press power once", "Rest the screen: just a small green dot. Touch or press to wake."),
    ]
    control_rows = "".join(f"<tr><th>{e(a)}</th><td>{e(b)}</td></tr>" for a, b in controls)
    hero_pal = data_uri(pals[0]["file"])
    # only sharp, full-size (466 px) keychain screenshots go in the hero
    hero_screens = "".join(f'<img src="{src}" alt="">' for src in
                           [hero_pal, sharp("listening"), s("weather"), sharp("chat"), sharp("music-now")] if src)

    return f'''<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Puffs Keychain</title>
<meta name="description" content="A little AI pal on your keys. Build it yourself from three off-the-shelf parts. Private, open source.">
<meta property="og:type" content="website">
<meta property="og:title" content="Puffs Keychain">
<meta property="og:description" content="A little AI pal on your keys. Build it yourself from three off-the-shelf parts. Private, open source.">
<meta property="og:url" content="https://trainundrwater.github.io/puffs-keychain/guide.html">
<meta property="og:image" content="https://trainundrwater.github.io/puffs-keychain/guide-images/og-card.png">
<meta property="og:image:width" content="1200">
<meta property="og:image:height" content="630">
<meta name="twitter:card" content="summary_large_image">
<meta name="twitter:image" content="https://trainundrwater.github.io/puffs-keychain/guide-images/og-card.png">
<style>
:root {{ --ink:#1d1d1f; --muted:#6e6e73; --soft:#f5f5f7; --line:#d2d2d7; --blue:#0071e3; }}
* {{ box-sizing:border-box; }}
html, body {{ overflow-x:hidden; overscroll-behavior-x:none; }}
html {{ scroll-behavior:smooth; }}
section[id] {{ scroll-margin-top:48px; }}
body {{ margin:0; font-family:-apple-system, BlinkMacSystemFont, "SF Pro Display", Inter, "Helvetica Neue", Arial, sans-serif;
       color:var(--ink); background:#fff; -webkit-font-smoothing:antialiased; }}
.w {{ max-width:1080px; margin:0 auto; padding:0 24px; }}
nav {{ position:sticky; top:0; z-index:5; background:rgba(255,255,255,.82); backdrop-filter:saturate(180%) blur(20px);
       border-bottom:1px solid rgba(0,0,0,.08); }}
nav .w {{ display:flex; align-items:center; gap:26px; height:48px; font-size:13px; }}
nav b {{ font-size:19px; margin-right:auto; letter-spacing:-.01em; }}
nav a {{ color:var(--ink); text-decoration:none; opacity:.8; }}
.hero {{ text-align:center; padding:64px 24px 72px; overflow:hidden; background:#fff; }}
.hero h1 {{ font-size:clamp(48px, 8vw, 96px); letter-spacing:-.035em; margin:0; line-height:1; animation:up 1s .1s both cubic-bezier(.2,.7,.2,1); }}
.hero h1, .hero > p, .pills {{ position:relative; z-index:1; }}
.hero > p {{ font-size:clamp(22px, 3vw, 30px); font-weight:600; color:var(--muted); margin:14px 0 0; animation:up 1s .25s both cubic-bezier(.2,.7,.2,1); }}
.hero .sub {{ font-size:19px; font-weight:400; max-width:560px; margin:0 auto 26px; line-height:1.45; animation-delay:1.6s; }}
.dev {{ position:relative; z-index:0; width:min(440px, 82vw); margin:34px auto 30px;
       animation:rise 1.6s .35s both cubic-bezier(.16,.8,.2,1); }}
.dev .photo {{ width:100%; display:block; }}
.glass {{ position:absolute; left:9.9%; top:9.5%; width:79.6%; aspect-ratio:1; border-radius:50%; overflow:hidden; background:#000;
         animation:on 1.2s 1.3s both ease-out; }}
.glass img {{ position:absolute; inset:0; width:100%; height:100%; object-fit:cover; opacity:0; animation:cycle 15s infinite; }}
.glass img:nth-child(2) {{ animation-delay:3s; }} .glass img:nth-child(3) {{ animation-delay:6s; }}
.glass img:nth-child(4) {{ animation-delay:9s; }} .glass img:nth-child(5) {{ animation-delay:12s; }}
.dev.nophoto .photo {{ display:none; }}
.dev.nophoto {{ width:min(360px, 80vw); margin:40px auto 50px; }}
.dev.nophoto .glass {{ position:relative; left:0; top:0; width:100%; box-shadow:0 0 0 12px #1c1c1e, 0 0 0 14px #3a3a3c, 0 30px 60px rgba(0,0,0,.3); }}
@keyframes up {{ from {{ opacity:0; transform:translateY(24px); }} to {{ opacity:1; transform:none; }} }}
@keyframes rise {{ from {{ opacity:0; transform:translateY(90px) scale(.9); }} to {{ opacity:1; transform:none; }} }}
@keyframes on {{ from {{ opacity:0; filter:brightness(2.5) blur(6px); }} to {{ opacity:1; filter:none; }} }}
@keyframes cycle {{ 0% {{ opacity:0; transform:scale(1.06); }} 4% {{ opacity:1; transform:scale(1); }} 20% {{ opacity:1; }}
  24% {{ opacity:0; }} 100% {{ opacity:0; }} }}
@media (prefers-reduced-motion: reduce) {{ *, *::before, *::after {{ animation:none !important; }} html {{ scroll-behavior:auto; }} .glass img:first-child {{ opacity:1; }} }}
.pills {{ display:flex; gap:8px; flex-wrap:wrap; justify-content:center; animation:up 1s 1.7s both; }}
.pills a {{ font-size:15px; border-radius:999px; padding:10px 18px; background:var(--soft); color:var(--ink); text-decoration:none; }}
section {{ padding:88px 0; }}
section + section {{ border-top:1px solid var(--line); }}
.eyebrow {{ color:#bf4800; font-weight:600; font-size:17px; margin:0 0 8px; }}
h2 {{ font-size:clamp(36px, 5.5vw, 56px); letter-spacing:-.03em; margin:0; line-height:1.06; }}
.lede {{ font-size:21px; color:var(--muted); max-width:680px; line-height:1.42; margin:16px 0 40px; }}
.grid {{ display:grid; grid-template-columns:repeat(3, 1fr); gap:20px; }}
.grid.four {{ grid-template-columns:repeat(2, 1fr); }}
.grid.four .tile {{ min-height:440px; padding-top:40px; }}
.grid.four .tile .screen {{ width:min(270px, 78%); }}
.grid.four .tile p {{ max-width:400px; margin:0 auto; }}
.tile {{ background:var(--soft); border-radius:28px; padding:34px 30px 30px; display:flex; flex-direction:column; text-align:center; min-height:380px; }}
.tile .vis {{ flex:1; display:flex; align-items:center; justify-content:center; margin-bottom:24px; }}
.tile p {{ margin:0; font-size:17px; line-height:1.42; color:var(--muted); }}
.tile p b {{ color:var(--ink); }}
.tile .screen {{ width:min(210px, 70%); }}
.screen {{ position:relative; aspect-ratio:1; border-radius:50%; overflow:hidden; background:#000;
          box-shadow:0 0 0 8px #1c1c1e, 0 0 0 10px #3a3a3c, 0 18px 36px rgba(0,0,0,.25); }}
.screen img {{ width:100%; height:100%; object-fit:cover; display:block; }}
.drawn .chat {{ position:absolute; inset:18% 12% 16%; display:flex; flex-direction:column; justify-content:center; gap:5px;
               font-size:11px; line-height:1.25; text-align:left; }}
.b {{ max-width:88%; padding:6px 10px; border-radius:14px; font-weight:600; }}
.b.me {{ align-self:flex-end; background:#0a84ff; color:#fff; border-bottom-right-radius:4px; }}
.b.p {{ align-self:flex-start; background:#2c2c2e; color:#fff; border-bottom-left-radius:4px; }}
.note {{ align-self:center; color:#8e8e93; font-size:.9em; }}
.screen.dot i {{ position:absolute; top:14%; left:50%; width:12px; height:12px; margin-left:-6px; border-radius:50%; background:#30d158;
                box-shadow:0 0 12px #30d158; }}
.badge {{ width:92px; height:92px; border-radius:50%; background:#ff9f0a; color:#fff; font-size:46px; font-weight:700;
         display:grid; place-items:center; box-shadow:0 12px 30px rgba(255,159,10,.4); }}
.icon {{ width:120px; color:var(--ink); }}
.vis .pill {{ margin-left:-30px; align-self:flex-end; background:#fff; border-radius:999px; padding:8px 14px; font-size:14px; font-weight:600;
             box-shadow:0 6px 18px rgba(0,0,0,.12); }}
.vis .pill .glyph {{ width:28px; height:28px; vertical-align:-6px; margin-right:10px; }}
.vis .pill.dark {{ margin:0; align-self:center; background:#2c2c2e; color:#fff; font-size:20px; padding:14px 26px; }}
.big b {{ display:block; font-size:clamp(56px, 7vw, 80px); letter-spacing:-.04em; line-height:1; }}
.big span {{ display:block; margin-top:10px; color:var(--muted); font-size:17px; font-weight:600; }}
.flow {{ display:flex; flex-direction:column; gap:6px; font-weight:700; font-size:22px; }}
.flow i {{ font-style:normal; color:var(--muted); font-size:14px; font-weight:500; }}
.flow .g {{ color:#248a3d; }}
.parts {{ display:grid; grid-template-columns:1.25fr 1fr; gap:20px; margin-bottom:20px; }}
.part {{ background:var(--soft); border-radius:28px; padding:34px 34px 30px; display:flex; flex-direction:column; }}
.part .ph {{ background:#fff; border-radius:20px; aspect-ratio:4/3; overflow:hidden; margin-bottom:24px; }}
.part .ph img {{ width:100%; height:100%; object-fit:contain; display:block; padding:6%; }}
.part .ph.board img {{ padding:2%; }}
.part h3 {{ margin:0 0 6px; font-size:22px; }}
.part p {{ margin:0 0 14px; color:var(--muted); font-size:16px; line-height:1.45; }}
.part a.buy {{ margin-top:auto; align-self:flex-start; background:var(--blue); color:#fff; border-radius:999px; padding:9px 18px; font-size:15px; }}
.part a.buy span {{ opacity:.8; margin-left:6px; }}
.buylist {{ list-style:none; padding:0; margin:0 0 48px; }}
.buylist li {{ display:flex; gap:16px; align-items:baseline; padding:14px 0; border-top:1px solid var(--line); }}
.buylist li b {{ flex:1; font-weight:600; }}
.buylist li span {{ color:var(--muted); }}
.device-hero {{ display:grid; grid-template-columns:1fr 1fr; gap:40px; align-items:center; margin-bottom:20px;
               background:#000; color:#f5f5f7; border-radius:28px; padding:56px; }}
.device-hero p {{ color:#a1a1a6; font-size:19px; line-height:1.45; margin:0; }}
.device-hero p b {{ color:#f5f5f7; }}
.keychain {{ position:relative; width:min(320px, 70vw); margin:0 auto; padding-top:34px; }}
.keychain .ring {{ position:absolute; top:0; left:50%; width:46px; height:46px; margin-left:-23px; border-radius:50%;
                  border:6px solid #8e8e93; }}
.keychain .screen {{ width:100%; box-shadow:0 0 0 14px #2c2c2e, 0 0 0 16px #48484a, 0 30px 60px rgba(0,0,0,.6); }}
.keychain .btn {{ position:absolute; right:-24px; width:10px; border-radius:4px; background:#48484a; }}
.photo-note {{ color:#6e6e73; font-size:12px; margin-top:22px; text-align:center; }}
.pals-row {{ display:grid; grid-template-columns:repeat(3, 1fr); gap:20px; margin-top:20px; }}
.pal {{ margin:0; background:var(--soft); border-radius:28px; padding:34px 24px 28px; text-align:center; }}
.pal .screen {{ width:min(190px, 70%); margin:0 auto; }}
.pal b {{ display:block; font-size:19px; margin-top:22px; }}
.pal span {{ color:var(--muted); font-size:15px; }}
.steps {{ list-style:none; padding:0; margin:0 0 56px; display:grid; grid-template-columns:repeat(4, 1fr); gap:20px; }}
.steps span {{ display:inline-grid; place-items:center; width:36px; height:36px; border-radius:50%; background:var(--ink); color:#fff;
              font-weight:700; margin-bottom:14px; }}
.steps b {{ display:block; font-size:19px; margin-bottom:6px; }}
.steps p {{ margin:0; color:var(--muted); font-size:15px; line-height:1.45; }}
h3 {{ font-size:24px; margin:40px 0 12px; }}
table {{ width:100%; border-collapse:collapse; font-size:16px; }}
th, td {{ text-align:left; padding:14px 0; border-top:1px solid var(--line); vertical-align:top; }}
th {{ width:32%; font-weight:600; padding-right:20px; }}
td {{ color:var(--muted); }}
section a {{ color:#0066cc; text-decoration:none; }}
footer {{ background:var(--soft); color:var(--muted); font-size:12px; padding:24px 0; }}
@media (max-width:820px) {{
  .grid, .grid.four, .pals-row, .steps, .parts {{ grid-template-columns:1fr; }}
  .device-hero {{ grid-template-columns:1fr; padding:40px 28px; }}
  .tile, .grid.four .tile {{ min-height:0; }}
  nav a {{ display:none; }}
}}
{MAC_CSS}</style>
</head>
<body>
<nav><div class="w"><b>Puffs Keychain</b><a href="#mac">Mac</a><a href="#software">Software</a><a href="#music">Music</a><a href="#cameras">Cameras</a><a href="#new">What’s new</a><a href="#device">Device</a>
<a href="#how">How it works</a><a href="#start">Getting started</a></div></nav>

<header class="hero">
  <h1>Puffs Keychain</h1>
  <p>A little AI pal on your keys.</p>
  <div class="dev{"" if photo("front") else " nophoto"}"><img class="photo" src="{photo("front")}" alt="The keychain: a round black screen in its case">
    <div class="glass">{hero_screens}</div></div>
  <p class="sub">Press once and ask for anything. Build it yourself from three parts, and it runs through your own Mac.</p>
  <div class="pills"><a href="#mac">Mac</a><a href="#software">Software</a><a href="#music">Music</a><a href="#cameras">Cameras</a><a href="#new">What’s new</a><a href="#device">Device</a><a href="#how">How it works</a><a href="#start">Getting started</a></div>
</header>

<section id="mac" class="mac">
  <p class="eyebrow">Puffs for Mac</p>
  <h2>The brains live<br>on your Mac.</h2>
  <p class="lede">A small menu bar app runs the Mac bridge. One look tells you Puffs is answering. One click restarts it.</p>
  <div class="desk"><div class="bar"><span>Wi-Fi</span><span class="pf">Puffs</span><span>Fri 4:15 PM</span></div>{mac_menu()}<div class="kc">{screen(s("listening"), "The keychain, listening")}</div></div>
  <div class="macfacts"><p><b>A dot that tells you.</b> Green when it’s answering, orange while it starts, red if it’s stuck, grey when you stopped it.</p>
  <p><b>Every feature, one switch.</b> Cameras, mail watching, Sonos, Mac jobs and away access. Pause cameras for an hour without a restart.</p>
  <p><b>Starts with your Mac.</b> It runs the bridge at login and keeps it running. Stop means stopped until you press Start.</p></div>
</section>

<section id="software"><div class="w">
  <p class="eyebrow">Software</p>
  <h2>Your AI pal.<br>More personal. More helpful.</h2>
  <p class="lede">Puffs runs on Claude through your Mac. It helps you get things done, remembers what matters to you, and hands off bigger stuff to your Mac.</p>
  <div class="grid">{software}</div>
</div></section>

<section id="music"><div class="w">
  <p class="eyebrow">Music</p>
  <h2>Control your music.<br>On every Sonos speaker.</h2>
  <p class="lede">Puffs finds the Sonos speakers on your home Wi-Fi and controls them directly. No Sonos account, no sign-in, no cloud.</p>
  <div class="grid four">{music}</div>
</div></section>

<section id="cameras"><div class="w">
  <p class="eyebrow">Cameras</p>
  <h2>Your Nest cameras.<br>Right on your keys.</h2>
  <p class="lede">Puffs works with Google Nest cameras through Google Home. When one spots a person or a car, the keychain wakes and plays a short clip with one line on what happened. Faces are checked on your Mac and never leave it.</p>
  <div class="grid four">{cameras}</div>
  <p class="setup-note">Setup: Google’s Device Access for your Nest account, a one-time $5 fee paid to Google. Pictures come straight from the camera to your Mac.</p>
</div></section>

<section id="new"><div class="w">
  <p class="eyebrow">What’s new</p>
  <h2>Feels like a phone.<br>Lasts like a watch.</h2>
  <p class="lede">iOS-style screens that follow your finger, a haptic motor you can feel, and a screen that rests when you do.</p>
  <div class="grid"><div class="tile "><div class="vis"><div class="big"><b>Haptics</b><span>tuned taps</span></div></div><p><b>Feel every tap.</b> A Haptics app to try and make patterns, and slider detents you can feel as they move.</p></div><div class="tile "><div class="vis"><div class="big"><b>Swipe</b><span>follows your finger</span></div></div><p><b>Pages follow your finger.</b> Drag right to go back with the last page sliding in underneath; short pages stretch and spring back.</p></div><div class="tile "><div class="vis"><div class="big"><b>Zzz</b><span>then a green dot</span></div></div><p><b>Rests when you do.</b> After a minute only the z’s show, then a small green dot. Press power once to rest it right away.</p></div><div class="tile "><div class="vis"><div class="big"><b>Turn</b><span>by turn</span></div></div><p><b>Talks like a call.</b> After each answer a chime plays, then it listens for you. It never listens over its own voice.</p></div><div class="tile "><div class="vis"><div class="big"><b>Off</b><span>until you press</span></div></div><p><b>Never listening on its own.</b> The mic opens only when you press, tap or hold the button.</p></div><div class="tile "><div class="vis"><div class="big"><b>iOS</b><span>Settings</span></div></div><p><b>Familiar Settings.</b> iOS-style lists, a Battery page, and a status bar whose battery fills with your charge.</p></div></div>
</div></section>

<section id="device"><div class="w">
  <p class="eyebrow">Device</p>
  <h2>Small. Round.<br>Full of life.</h2>
  <p class="lede">Build your AI assistant with off-the-shelf parts from Amazon. Add a buzz motor and a fuller speaker if you like.</p>
  <div class="parts">{part_cards}</div>
  <h3 class="upg">Optional upgrades</h3>
  <div class="parts even">{upgrade_cards}</div>
  <div class="grid">{device_tiles}</div>
  <div class="pals-row">{pal_cards}</div>
</div></section>

<section id="how"><div class="w">
  <p class="eyebrow">How it works</p>
  <h2>Private. Built by you.<br>Tested hard.</h2>
  <p class="lede">Your voice never leaves your house. Off-the-shelf parts. And automated pressure testing on every build.</p>
  <div class="grid">{how}</div>
</div></section>

<section id="start"><div class="w">
  <p class="eyebrow">Getting started</p>
  <h2>Up and running<br>in four steps.</h2>
  <p class="lede">Three parts from Amazon, about $85 in all. The <a href="GUIDE.md">full manual</a> walks through each step, with fixes for the usual snags.</p>
  <h3>What to buy</h3>
  <ul class="buylist">{buy_rows}{upgrade_rows}</ul>
  <ol class="steps">{step_html}</ol>
  <h3>Tech specs</h3>
  <table>{spec_rows}</table>
  <h3>Controls</h3>
  <table>{control_rows}</table>
  <h3>Go deeper</h3>
  <table>
    <tr><th>The full manual</th><td><a href="GUIDE.md">GUIDE.md</a>: every screen, setting and gesture, flashing, the Mac bridge and fixing problems.</td></tr>
    <tr><th>Building it</th><td><a href="BUILDING.md">BUILDING.md</a>: firmware, the wake word, making your own pals.</td></tr>
  </table>
</div></section>

<footer><div class="w">Puffs Keychain is a personal project, not a product, and isn’t affiliated with or endorsed by Sonos, Apple, Spotify or Google. Google, Nest and Google Home are trademarks of Google LLC. Claude is made by Anthropic. The ESP32-S3 board is made by Waveshare. Cover art in the Music pictures: public-domain paintings from The Met’s Open Access collection. The camera pictures are a real frame from the author’s own Nest camera.</div></footer>
</body>
</html>
'''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--pals", required=True, help="JSON list of {name, file, line}")
    ap.add_argument("--shots", help="folder of keychain screenshots (listening.png, weather.png, ...)")
    ap.add_argument("--out", default=str(DOCS / "guide.html"))
    a = ap.parse_args()
    pals = json.loads(Path(a.pals).read_text())
    out = Path(a.out)
    out.write_text(page(pals, a.shots))
    print(f"wrote {out} ({out.stat().st_size // 1024} KB)")


if __name__ == "__main__":
    main()
