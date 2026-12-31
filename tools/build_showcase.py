#!/usr/bin/env python3
"""Build guide.html: the Puffs Keychain showcase page, laid out like an Apple
product page (10 Dec): a short title, then Software, Music (13 Dec),
Device and How it works as dense grids of tiles (one big picture and a few words each), then
Getting started (install steps and the specs table). docs/GUIDE.md stays the
full text manual.

    python3 tools/build_showcase.py --shots DIR [--out FILE]

Every picture is written into the page, so it's one file that opens anywhere.
--shots is a folder of keychain screenshots (466 x 466) named
like the SHOTS keys below; a missing one falls back to the drawn picture in
docs/guide-images/. No third-party Python packages needed.

Numbers that haven't been measured yet (battery life, soak-test counts) live in
MEASURED below; leave a value as None and the tile says it's being measured.
"""
import argparse
import base64
import html
import os
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DOCS = ROOT / "docs"
IMG = DOCS / "guide-images"

# screenshot name -> the drawn stand-in in docs/guide-images/
SHOTS = {
    "listening": None, "chat": "chat.jpg", "weather": None, "watching": None,
    "apps": None, "settings": "settings.jpg", "home": None, "draft": "draft-talk.jpg",
    "alerts": None, "memory": None, "jobs": None,
    "music-now": None, "music-speakers": None, "music-recent": None, "music-controls": None,
}
# The Music screens' covers are public-domain paintings from The Metropolitan
# Museum of Art's Open Access collection (CC0): Hokusai, "Under the Wave off
# Kanagawa"; Van Gogh, "Wheat Field with Cypresses"; Monet, "Bridge over a Pond
# of Water Lilies".
# Fill these in from real runs only (never guess). None = "being measured".
# The 850 mAh cell, resting on battery: 100% to 10% in about 9.8 h (night of 19 Dec, battery.log).
BATTERY_ESTIMATE = "~10 hrs"
MEASURED = {
    "battery_hours": "About 10 hours resting (measured overnight)",   # 850 mAh, 19 Dec night, Z's then the green dot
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
# Product pictures of Puffs (20 Dec): renders the owner made with ChatGPT, labelled as renders in the footer.
RENDER = {k: IMG / "renders" / f"{k}.webp" for k in ("pocket", "size-top", "back", "sonos")}


def render(key, alt, cls="shot", lazy=True, moving=False):
    p = RENDER[key]
    if moving and p.exists():
        return f'<figure class="{cls}">{motion(key, src(p), alt)}</figure>'
    return f'<figure class="{cls}"><img src="{src(p)}" alt="{e(alt)}"{" " + LAZY if lazy else ""}></figure>' if p.exists() else ""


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
    ("YTKavq 850 mAh LiPo battery (102535)", "Fills the back of the case. Solder the board’s small MX1.25 plug onto it, red to +.",
     "https://www.amazon.com/s?k=YTKavq+102535", "($9)", "battery"),
    ("SanDisk 32 GB microSD card", "Holds the Faces and your chat history.",
     "https://www.amazon.com/dp/B00M55C0NS", "($22)", None),
]
MIME = {".png": "image/png", ".jpg": "image/jpeg", ".jpeg": "image/jpeg", ".webp": "image/webp", ".gif": "image/gif"}
e = html.escape


def data_uri(path) -> str:
    p = Path(path)
    return f"data:{MIME[p.suffix.lower()]};base64," + base64.b64encode(p.read_bytes()).decode()


# Where the page is written (set in main). Pictures that live in the repo next to the page are linked, not
# written in, so the browser fetches each one once, caches it, and loads the ones below the fold only when
# you scroll to them (the page was 1.76 MB of base64 with the same shots written in up to three times).
# Pictures from outside the repo are written in.
OUT_DIR = DOCS


def src(path) -> str:
    p = Path(path).resolve()
    try:
        p.relative_to(ROOT)
    except ValueError:
        return data_uri(p)
    return os.path.relpath(p, OUT_DIR).replace(os.sep, "/")


def shot(name, shots_dir):
    if shots_dir:
        for ext in (".webp", ".png", ".jpg"):
            p = Path(shots_dir) / f"{name}{ext}"
            if p.exists():
                return src(p)
    if SHOTS.get(name) and (IMG / SHOTS[name]).exists():
        return src(IMG / SHOTS[name])
    return ""


def photo(key):
    p = PHOTO[key]
    return src(p) if p.exists() else ""


LAZY = 'loading="lazy" decoding="async"'


def screen(img, alt, cls=""):
    """A round keychain screen."""
    return f'<div class="screen {cls}"><img src="{img}" alt="{e(alt)}" {LAZY}></div>' if img else ""


def motion(name, poster, alt):
    """A short silent loop (docs/guide-images/motion/). The still shows first, and stays if the visitor asked for
    less motion or has no script. Nothing downloads until it's near the screen; it pauses when it isn't (SCRIPT)."""
    return (f'<video class="mo" muted loop playsinline preload="none" poster="{poster}" aria-label="{e(alt)}">'
            f'<source src="guide-images/motion/{name}.mp4" type="video/mp4"></video>')


def screen_mo(name, img, alt):
    return f'<div class="screen">{motion(name, img, alt)}</div>' if img else ""


SCRIPT = """<script>
(function () {
  var v = [].slice.call(document.querySelectorAll('video.mo'));
  if (!('IntersectionObserver' in window) || matchMedia('(prefers-reduced-motion: reduce)').matches) return;
  function go(x) { var p = x.play(); if (p) p.catch(function () {}); }
  var seen = new IntersectionObserver(function (es) { es.forEach(function (n) {
    n.target.near = n.isIntersecting;
    if (n.isIntersecting && !n.target.held) go(n.target); else n.target.pause();
  }); }, { rootMargin: '150px 0px' });
  v.forEach(function (x) { seen.observe(x); x.addEventListener('click', function () { x.held = !x.held; x.held ? x.pause() : go(x); }); });
})();
</script>"""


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
# Same rows as the real menu (mac/README.md); owner OK'd this mockup 18 Dec.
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
    return ('<div class="menu" aria-label="The menu bar app"><div class="mh"><div class="paw">🐾</div><div><b>The bridge</b>'
            '<span>Running since 6:42 AM · answering</span></div></div>'
            '<div class="mk">The puck: seen 12 s ago · battery 78%</div><div class="mb"><i>Stop</i><i class="p">Restart</i></div>'
            '<div class="mg">RUNS ON</div><div class="seg"><i class="on">Mac + Anthropic</i><i>OpenAI</i></div>'
            '<div class="mg">FEATURES</div><div class="mbox">'
            + mac_row("cam", "Camera alerts", "4 cameras · last alert 4:12 PM", True, '<span class="chip">Pause 1 h</span>')
            + mac_row("mail", "Watching mail &amp; to-dos", "Every 15 min · drafts only")
            + mac_row("music", "Music (Sonos)", "7 rooms")
            + mac_row("away", "Away access", "Reach the puck off home Wi-Fi", False)
            + '</div><div class="mg">VOICE</div><div class="mbox">'
            + mac_row("voice", "Kokoro", "Chatterbox loaded · 3.1 GB", None, '<span class="chip">Free memory</span>')
            + '</div><div class="mf"><span>Open log</span><span>Open settings file</span><span>Quit</span></div></div>')


MAC_CSS = """
.mac { background:#000; color:#f5f5f7; text-align:center; padding:96px 24px 0; overflow:hidden; border-top:0; }
.mac .eyebrow { color:#ff9f0a; }
.mac h2 { font-size:clamp(48px, 8vw, 96px); letter-spacing:-.035em; line-height:1; }
.mac .lede { margin:18px auto 0; color:#a1a1a6; font-size:clamp(19px, 2.4vw, 24px); max-width:640px; }
.desk { position:relative; max-width:980px; height:760px; margin:56px auto 0; border-radius:28px 28px 0 0; overflow:hidden;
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
.seg { display:grid; grid-template-columns:1fr 1fr; background:#e3e3e8; border-radius:9px; padding:2px; }
.seg i { font-style:normal; text-align:center; padding:6px; border-radius:7px; font-weight:500; color:#3a3a3c; }
.seg i.on { background:#fff; box-shadow:0 1px 3px rgba(0,0,0,.15); color:#1d1d1f; }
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
@media (max-width:820px) { .parts.even { grid-template-columns:1fr; } .desk { height:640px; } .menu { position:relative; right:auto; top:auto; margin:24px auto 0; width:auto; max-width:330px; zoom:1; } .desk { height:auto; padding:0 16px 24px; } .desk .bar { margin:0 -16px; } .kc { display:none; }
  .macfacts { grid-template-columns:1fr; } }
.macbox { min-height:0; margin-top:0; }
.macbox .dimg.mac-mini { align-items:center; justify-content:space-evenly; padding:48px 40px; margin:0; }
.macbox .mac-mini .menu { width:400px; }
.macbox .mac-mini .kc { position:static; width:300px; flex:none; }
@media (max-width:900px) { .macbox .dimg.mac-mini { padding:22px 16px; } .macbox .mac-mini .menu { flex:1; width:auto; min-width:0; max-width:400px; zoom:1; } .macbox .mac-mini .kc { display:none; } }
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


def page(shots_dir) -> str:
    s = lambda n: shot(n, shots_dir)
    sharp = lambda n: next((src(p) for ext in (".webp", ".png")
                            for p in [Path(shots_dir or "/nonexistent") / f"{n}{ext}"] if p.exists()), "")

    software = "".join([
        tile(screen(s("apps"), "The app drawer: Chat, Faces, Gallery, Sonos, Cameras and Notes, with the Silent switch on top"),
             "<b>Everything, one swipe up.</b> Swipe up on home for Chat, Faces, Gallery, Sonos, Cameras, Notes, Settings and Guide. "
             "Hold an icon to move it. Silent is the switch at the top.", "apps"),
        tile(screen(s("gallery-grid"), "The Gallery: a grid of drawings the puck made"),
             "<b>Draws for you.</b> Ask for a picture. A card in Messages shows what you asked for until it’s ready, then it’s saved in Gallery, where moving drawings play."),
        tile(screen_mo("just-ask", sharp("v2-listening"), "Pip the penguin listening"),
             "<b>Just ask.</b> Press the top button or tap the mic, and it answers out loud. With OpenAI, keep talking back and forth like a call."),
        tile(screen_mo("memory", s("memory"), "A chat where the puck is told to remember something") or
             bubbles([("me", "Remember I like my coffee black."), ("p", "Got it. Black, no fuss."), ("n", "Saved to memory")]),
             "<b>Learns as you use it.</b> Tell it once and it remembers."),
        tile(screen(sharp("v2-alerts"), "Notifications") or '<div class="badge">2</div>',
             "<b>Tells you what needs your attention.</b> To-dos and what you asked it to watch for, in Alerts. "
             "Pull down on home for the weather, your next event and your music."),
        tile(screen(s("notes"), "Voice notes: a list of saved notes"),
             "<b>Takes notes.</b> Record a thought or a whole meeting. Your Mac writes up a title, a summary and the to-dos."),
        tile(screen(sharp("v2-messages"), "Messages"),
             "<b>Answers right in Messages.</b> Research, summaries and plans come back in the same chat. Scroll up to read it all."),
        tile(screen(s("draft"), "An email draft"),
             "<b>Writes your emails.</b> In your style, saved as a draft. Edit it by voice right on the puck, then send it yourself."),
        '<div class="tile faces"><div class="vis">' + "".join(
            screen_mo(f"face-{k}", s(f"face-{k}"), a) for k, a in (("pip", "Pip the penguin"), ("juniper", "Juniper the hare"),
                                                                 ("finn", "Finn the orca"), ("ollie", "Ollie the otter")))
        + '</div><p><b>Pick your face.</b> Pip, Juniper, Finn and Ollie. The one you choose lives in front of the clock.</p></div>',
    ])


    cameras = "".join([
        tile(screen(s("cam-wake"), "A Nest camera alert, full screen"),
             "<b>Wakes up and shows you.</b> When something happens, a short clip plays full screen from any screen, with one line on what happened."),
        tile(screen(s("cam-card"), "Notifications with a camera alert"),
             "<b>Missed it? It’s in Cameras.</b> Today’s events are in the Cameras app. Tap one to play the clip again."),
        tile(screen(s("cam-messages"), "A camera card in Messages"),
             "<b>Says what happened.</b> You get one line on it: a car pulling in, a UPS driver at the door. It never guesses who a person is."),
        tile(screen_mo("cam-told", s("cam-told"), "Telling the puck that was you"),
             "<b>Just tell it.</b> Say “that’s us” and it learns, so it won’t alert you next time. No wake-ups at night."),
    ])
    # Sonos (owner's review 20 Dec): one panel, Now playing, with the other three screens as lines of text
    music = (f'<div class="panel"><div class="pv">{render("sonos", "The puck playing music", "render")}</div><div class="pt">'
             '<p><b>Now playing.</b> When music is on, raise the puck to see the song and its cover.</p>'
             '<p><b>Every room, any group.</b> Tap the speakers at the top of Now playing, then tap a room to join or leave. Each room is a tile that fills with its volume and shows the percent.</p>'
             '<p><b>Volume ring.</b> Drag around the edge to set the volume, or press the two buttons while Sonos is open.</p>'
             '<p><b>Recently played.</b> Tap to start it again on the same speakers. Apple Music &amp; Spotify, side by side.</p>'
             '<p><b>Or just ask.</b> “Play Debussy in the kitchen.”</p></div></div>')

    battery_big = BATTERY_ESTIMATE   # the short number on the tile (README tech specs say how it was measured)
    device_tiles = "".join([
        tile(big("$85", "three parts"), "<b>You’re the key.</b> No custom boards. No 3D printer."),
        tile(big("51 mm", "across"), "<b>About the size of a watch face.</b> A 1.75″ round touchscreen, 466 × 466."),
        tile(big("240", "MHz × 2 cores"), "<b>ESP32-S3.</b> Two 240 MHz cores, Wi-Fi &amp; 8 MB of memory."),
        tile(big(e(battery_big), "resting on battery"), "<b>850 mAh battery.</b> Fills the back of the case. Charges over USB-C."),
        tile(big("2 + 1", "mics &amp; speaker"), "<b>Hears you, talks back.</b> Two mics to hear you clearly, and a speaker to answer. Swap in the PUI speaker for a fuller voice."),
        tile(big("↑", "raise to wake"), "<b>Motion sensor.</b> Raise it and it wakes with a wave."),
    ])
    part_cards = "".join(
        f'<div class="part"><div class="ph{" board" if k == "angle" else ""}"><img src="{photo(k)}" alt="{e(n)}" {LAZY}></div>'
        f'<h3>{e(n.split(" (")[0].split(",")[0])}</h3><p>{e(d)}</p>'
        f'<a class="buy" href="{u}">Buy on Amazon<span>{e(p)}</span></a></div>' for n, d, u, p, k in BUY if k)
    upgrade_line = " and ".join(f'<a href="{u}">{e(n.split(" (")[0].replace(" speaker", ""))}</a>' for n, d, u, st, p, k in UPGRADES)

    return f'''<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Meet the puck</title>
<meta name="description" content="The remote that talks back. Music, cameras and drawings from one small round screen. Build it yourself; it’s open source.">
<meta property="og:type" content="website">
<meta property="og:title" content="Meet the puck.">
<meta property="og:description" content="The remote that talks back. Music, cameras and drawings from one small round screen. Build it yourself; it’s open source.">
<meta property="og:url" content="https://trainundrwater.github.io/puffs-keychain/guide.html">
<meta property="og:image" content="https://trainundrwater.github.io/puffs-keychain/guide-images/og-card.png">
<meta property="og:image:width" content="1200">
<meta property="og:image:height" content="630">
<meta name="twitter:card" content="summary_large_image">
<meta name="twitter:image" content="https://trainundrwater.github.io/puffs-keychain/guide-images/og-card.png">
<style>
:root {{ --ink:#1d1d1f; --muted:#6e6e73; --soft:#f5f5f7; --line:#d2d2d7; --blue:#0071e3; }}
* {{ box-sizing:border-box; }}
/* clip, not hidden: overflow hidden on both html and body makes body its own scroller, and the sticky nav then scrolls away */
html, body {{ overflow-x:clip; overscroll-behavior-x:none; }}
html {{ scroll-behavior:smooth; }}
section[id] {{ scroll-margin-top:48px; }}
body {{ margin:0; font-family:-apple-system, BlinkMacSystemFont, "SF Pro Display", Inter, "Helvetica Neue", Arial, sans-serif;
       color:var(--ink); background:#fff; -webkit-font-smoothing:antialiased; }}
.w {{ max-width:1080px; margin:0 auto; padding:0 24px; }}
nav {{ position:sticky; top:0; z-index:5; background:rgba(255,255,255,.82); backdrop-filter:saturate(180%) blur(20px);
       border-bottom:1px solid rgba(0,0,0,.08); }}
nav .w {{ display:flex; align-items:center; gap:26px; height:48px; font-size:13px; }}
nav b {{ font-size:19px; margin-right:auto; letter-spacing:-.01em; }}
nav b {{ margin-right:0; }}
nav .links {{ display:flex; gap:26px; margin-left:auto; }}
nav a {{ color:var(--ink); text-decoration:none; opacity:.8; white-space:nowrap; }}
nav a.gh {{ opacity:1; color:var(--blue); }}
.pills a.gh {{ background:var(--ink); color:#fff; }}
.grid.two.pics {{ margin-bottom:20px; }}
.pics .shot {{ margin:0; }}
.grid.two {{ grid-template-columns:1fr 1fr; }}
.tile.ai {{ min-height:0; padding:40px 36px 34px; }}
.tile.ai .big b {{ font-size:clamp(40px, 5vw, 56px); }}
.grid.cams {{ grid-template-columns:repeat(4, 1fr); gap:16px; }}
.grid.cams .tile {{ padding:28px 22px 24px; min-height:0; }}
.grid.cams .tile p {{ font-size:15px; }}
.grid.cams .tile .screen {{ width:min(180px, 80%); }}
.grid.nums .tile {{ min-height:0; padding:30px 26px 26px; }}
.grid.nums .tile .vis {{ margin-bottom:12px; }}
.grid.nums {{ margin-bottom:20px; }}
.panel {{ display:grid; grid-template-columns:1fr 1.1fr; gap:48px; align-items:center; background:var(--soft); border-radius:28px; padding:56px; }}
.panel .screen {{ width:min(300px, 80%); margin:0 auto; }}
.panel p {{ margin:0 0 18px; font-size:19px; line-height:1.42; color:var(--muted); }}
.panel p b {{ color:var(--ink); }}
.shot {{ margin:0 auto 20px; border-radius:28px; overflow:hidden; background:#e9e9ea; }}
.shot img, .shot video {{ display:block; width:100%; height:auto; }}
.hero-shot {{ width:min(1080px, 100%); aspect-ratio:16/9; margin:34px auto 30px; animation:rise 1.4s .3s both cubic-bezier(.16,.8,.2,1); }}
.hero-shot img {{ height:100%; object-fit:cover; object-position:50% 40%; }}
figure.render {{ margin:0; }} figure.render img {{ width:100%; border-radius:20px; display:block; }}
#device .part .ph {{ aspect-ratio:16/9; }}
.build .cta {{ display:flex; gap:28px; align-items:center; flex-wrap:wrap; }}
.build .cta a.buy {{ background:var(--blue); color:#fff; border-radius:999px; padding:12px 22px; font-size:17px; }}
.about {{ padding:48px 0; }}
.about p {{ margin:0; max-width:780px; font-size:17px; line-height:1.5; color:var(--muted); }}
.about p b {{ color:var(--ink); }}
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
.duo {{ background:#fff; padding:22px 0 56px; text-align:left; }}
.duo .w2 {{ max-width:1400px; margin:0 auto; padding:0 22px; display:grid; grid-template-columns:1fr 1fr; gap:22px; }}
.dtile {{ border-radius:28px; overflow:hidden; display:flex; flex-direction:column; min-height:600px; animation:up 1s .1s both cubic-bezier(.2,.7,.2,1); }}
.duo .w2.one {{ grid-template-columns:1fr; }}
.w2.one .dimg video, .w2.one .dimg img {{ aspect-ratio:16/9 !important; object-position:50% 30% !important; }}
@media (max-width: 900px) {{ .w2.one .dimg video, .w2.one .dimg img {{ aspect-ratio:4/3 !important; }} .w2.one .dtile {{ min-height:0; }} }}
.dtile.light {{ background:#f5f5f7; color:var(--ink); }}
.dtile.dark {{ background:#000; color:#f5f5f7; animation-delay:.2s; }}
.dhead {{ display:flex; justify-content:space-between; align-items:flex-start; gap:16px; padding:44px 40px 0; }}
.dhead h1, .dhead h2 {{ font-size:clamp(36px, 3.6vw, 56px); white-space:nowrap; letter-spacing:-.03em; line-height:1.02; margin:0; font-weight:600; }}
.dhead p {{ font-size:clamp(19px, 2vw, 26px); margin:10px 0 0; }}
.dbtn {{ display:flex; gap:12px; flex-wrap:nowrap; justify-content:flex-end; padding-top:6px; }}
.dbtn a {{ font-size:15px; border-radius:999px; padding:9px 18px; text-decoration:none; white-space:nowrap; }}
.dbtn a.o {{ border:1px solid #0071e3; color:#0071e3; }}
.dark .dbtn a.o {{ border-color:#2997ff; color:#2997ff; }}
.dbtn a.f {{ background:#0071e3; color:#fff; border:1px solid #0071e3; }}
.dimg {{ flex:1; display:flex; align-items:flex-end; justify-content:center; margin-top:28px; overflow:hidden; }}
.dimg figure, .dimg img, .dimg figure video {{ width:100%; margin:0; display:block; }}
.light .dimg figure.render img, .light .dimg img, .light .dimg video {{ border-radius:0; aspect-ratio:4/3; object-fit:cover; object-position:50% 35%; border-radius:0 !important; }}
.mac-mini {{ position:relative; align-items:flex-start; justify-content:flex-start; padding:8px 0 0 9%; }}
.mac-mini .menu {{ position:relative; right:auto; top:auto; zoom:1.05; margin:0; flex:none; }}
.light .dimg figure {{ border-radius:0 !important; overflow:hidden; }}
.mac-mini .kc {{ position:absolute; left:auto; top:auto; right:5%; bottom:-50px; width:min(250px, 36%); }}
.duo .sub {{ text-align:center; font-size:21px; color:var(--muted); max-width:640px; margin:40px auto 0; line-height:1.42; padding:0 24px; }}
@media (max-width: 900px) {{ .duo .w2 {{ grid-template-columns:1fr; }} .dtile {{ min-height:520px; }} .dhead {{ flex-direction:column; padding:34px 28px 0; }} .dbtn {{ justify-content:flex-start; }} }}
section {{ padding:72px 0; }}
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
.tile.wide {{ grid-column:1 / -1; flex-direction:row; align-items:center; gap:40px; min-height:0; padding:40px 48px; text-align:left; }}
.tile.wide .vis {{ flex:0 0 220px; margin:0; }}
.tile.wide p {{ font-size:19px; max-width:640px; }}
@media (max-width: 900px) {{ .tile.wide {{ flex-direction:column; text-align:center; gap:16px; }} .tile.wide .vis {{ flex:none; }} }}
.tile .screen {{ width:min(210px, 70%); }}
.tile.faces {{ grid-column:1 / -1; }}
.tile.apps {{ grid-column:span 2; flex-direction:row; align-items:center; gap:36px; text-align:left; }}
.tile.apps .vis {{ flex:0 0 46%; margin:0; }}
.tile.apps .screen {{ width:min(270px, 100%); }}
.tile.apps p {{ font-size:19px; }}
.tile.faces .vis {{ gap:36px; }}
.tile.faces .screen {{ width:auto; flex:1 1 0; max-width:170px; }}
@media (max-width: 900px) {{ .tile.apps {{ grid-column:auto; flex-direction:column; text-align:center; gap:0; }} .tile.apps .vis {{ flex:1; margin-bottom:24px; }} .tile.faces {{ grid-column:auto; }} .tile.faces .vis {{ display:grid; grid-template-columns:1fr 1fr; }} .tile.faces .screen {{ width:100%; margin:0 auto; }} }}
.screen {{ position:relative; aspect-ratio:1; border-radius:50%; overflow:hidden; background:#000;
          box-shadow:0 0 0 8px #1c1c1e, 0 0 0 10px #3a3a3c, 0 18px 36px rgba(0,0,0,.25); }}
.screen img, .screen video {{ width:100%; height:100%; object-fit:cover; display:block; }}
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
  .grid.cams {{ grid-template-columns:1fr 1fr; }}
  .grid.two {{ grid-template-columns:1fr; }}
  .panel {{ grid-template-columns:1fr; padding:36px 26px; gap:28px; }}
  /* phones: the links stay, as a row you swipe sideways under the title */
  nav .w {{ flex-wrap:wrap; height:auto; gap:0 18px; padding-top:10px; }}
  nav .links {{ order:3; flex:1 0 100%; margin:0 -24px; padding:8px 24px 10px; gap:20px; overflow-x:auto; scrollbar-width:none;
               -webkit-mask-image:linear-gradient(90deg, #000 85%, transparent); }}
  nav .links::-webkit-scrollbar {{ display:none; }}
  nav a.gh {{ margin-left:auto; }}
  section[id] {{ scroll-margin-top:84px; }}
}}
{MAC_CSS}</style>
</head>
<body>
<nav><div class="w"><b>The puck</b><div class="links"><a href="#software">What it does</a><a href="#music">Music</a><a href="#cameras">Cameras</a><a href="#device">Inside</a><a href="#ai">How it thinks</a><a href="#start">Build</a></div><a class="gh" href="https://github.com/TrainUndrwater/puffs-keychain">GitHub</a></div></nav>

<header class="duo"><div class="w2 one">
  <div class="dtile light">
    <div class="dhead"><div><h1>Meet the puck.</h1><p>The remote that talks back.</p></div>
      <div class="dbtn"><a class="o" href="#start">Build your own</a><a class="f" href="#software">Learn more</a></div></div>
    <div class="dimg">{render("pocket", "The puck peeking out of a jeans pocket, with Juniper the hare on its screen", moving=True)}</div>
  </div>
</div>
  <p class="sub">Ask for a drawing of a fox. Hand off an email. Play music in any room. See who just pulled in. Press the button and tell it what you want.</p>
</header>

<section id="software"><div class="w">
  <p class="eyebrow">What it does</p>
  <h2>It draws. It remembers.<br>Sometimes it’s a bunny.</h2>
  <p class="lede">Ask about your day, keep a list, or ask for a picture. It answers out loud and remembers what you tell it.</p>
  <div class="grid">{software}</div>
  <p class="setup-note">Notes: the recording becomes text on your Mac, and only that text goes to Anthropic (Claude) to write it up, whichever provider you picked. Ask about a note while OpenAI is on, and that note’s text goes to OpenAI.</p>
</div></section>

<section id="music"><div class="w">
  <p class="eyebrow">Music</p>
  <h2>Every Sonos speaker.<br>One little puck.</h2>
  <p class="lede">The puck finds the Sonos speakers on your home Wi-Fi and controls them directly.</p>
  {music}
</div></section>

<section id="cameras"><div class="w">
  <p class="eyebrow">Cameras</p>
  <h2>Someone’s here.<br>The puck shows you.</h2>
  <p class="lede">When a Google Nest camera sees something, the puck wakes and plays a short clip with one line on what happened. You choose what counts: any motion, or only deliveries. Faces are checked on your Mac and never leave it.</p>
  <div class="grid cams">{cameras}</div>
  <p class="setup-note">Setup: Google’s Device Access for your Nest account, a one-time $5 fee paid to Google. Pictures come straight from the camera to your Mac.</p>
</div></section>

<section id="device"><div class="w">
  <p class="eyebrow">Inside</p>
  <h2>Small. Round.<br>The back is less cute.</h2>
  <p class="lede">Three off-the-shelf parts, about $85.</p>
  <div class="grid two pics">{render("size-top", "The puck next to a quarter and an AirPods case, with Finn the orca on its screen")}{render("back", "The back of the puck: battery, speaker, buzz motor and wires")}</div>
  <div class="grid nums">{device_tiles}</div>
  <div class="parts">{part_cards}</div>
  <p class="setup-note">Optional upgrades: the {upgrade_line}.</p>
</div></section>

<section id="ai"><div class="w">
  <p class="eyebrow">How it thinks</p>
  <h2>You pick the AI.<br>The puck stays the same.</h2>
  <p class="lede">The puck works with Anthropic or OpenAI, and you switch with one tap on your Mac. The model you pick powers everything: answers, reading mail when you ask, watching for what needs you and describing camera clips.</p>
  <div class="grid two">
    <div class="tile ai"><div class="vis"><div class="big"><b>Mac + Anthropic</b><span>on your Mac</span></div></div>
      <p><b>Press to talk.</b> Your Mac turns your voice into text and speaks the answer, so conversation audio stays on your Mac.</p></div>
    <div class="tile ai"><div class="vis"><div class="big"><b>OpenAI</b><span>live voice</span></div></div>
      <p><b>Talk like a phone call.</b> Start a call and keep talking naturally. The puck sends live audio directly to OpenAI, so you can ask follow-ups or interrupt without pressing send. Your words show up as you say them. Choose Marin, Gleam or Meridian.</p></div>
  </div>
  <p class="setup-note">Your keys and notes stay on your Mac. In Mac + Anthropic mode, speech is turned into text and spoken replies are made on your Mac. In OpenAI mode, live call audio streams directly to OpenAI. When a feature needs information, relevant conversation, notes or camera pictures may be sent to the provider you picked. Set estimated spending limits on your Mac.</p>
</div></section>

<section id="mac"><div class="w">
  <p class="eyebrow">The Mac</p>
  <h2>The Mac does<br>the paperwork.</h2>
  <p class="lede">A small menu bar app looks up mail and calendar, handles camera alerts and writes up your voice notes. It starts by itself and stays out of the way.</p>
  <div class="dtile dark macbox"><div class="dimg mac-mini">{mac_menu()}<div class="kc">{screen_mo("mac-home", s("mac-home"), "Ollie the otter on the puck")}</div></div></div>
</div></section>

<section id="start" class="build"><div class="w">
  <p class="eyebrow">Build your own</p>
  <h2>Up and running<br>in four steps.</h2>
  <p class="lede">Flash the puck, copy the Faces to the card, start the Mac app, and join Wi-Fi. The README walks through each step, with the parts list and tech specs.</p>
  <p class="setup-note" style="margin-bottom:22px">What it costs: about $85 in parts. AI use is billed separately by Anthropic or OpenAI. Nest cameras need Google’s one-time $5 fee.</p>
  <div class="cta"><a class="buy" href="https://github.com/TrainUndrwater/puffs-keychain#install">Read the setup guide</a><a href="GUIDE.md">Full manual ›</a><a href="BUILDING.md">Firmware and Faces ›</a></div>
</div></section>

<section id="about" class="about"><div class="w">
  <p><b>About the project.</b> The puck is a personal project by Christian Bingham, an exploration of how AI can feel more personal away from the phone. It was designed and directed by Christian and built with AI-assisted development: Claude Code wrote most of the firmware, the Mac bridge and the tests, and every build runs on a real puck before it ships. It’s open source under the MIT license. <a href="https://github.com/TrainUndrwater/puffs-keychain">Source on GitHub ›</a></p>
</div></section>

<footer><div class="w">Pictures of the puck are renders and retouched photos. The puck is a personal project, not a product, and isn’t affiliated with or endorsed by Sonos, Apple, Spotify or Google. Google, Nest and Google Home are trademarks of Google LLC. Claude is made by Anthropic. GPT is made by OpenAI. The ESP32-S3 board is made by Waveshare. Cover art in the Music pictures: public-domain paintings from The Met’s Open Access collection. The camera pictures are a real frame from the author’s own Nest camera.</div></footer>
{SCRIPT}
</body>
</html>
'''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--pals", help="ignored (the page no longer embeds pal pictures)")
    ap.add_argument("--shots", help="folder of keychain screenshots (listening.png, weather.png, ...)")
    ap.add_argument("--out", default=str(DOCS / "guide.html"))
    ap.add_argument("--full", action="store_true", help="write the long single page instead of the tour and topic pages")
    a = ap.parse_args()
    out = Path(a.out)
    global OUT_DIR
    OUT_DIR = out.resolve().parent
    full = page(a.shots)
    if a.full:
        out.write_text(full)
    else:
        # guide.html is a short tour; faces, chat, sonos and nest-cameras.html hold the detail (tools/build_tour.py)
        import build_tour
        build_tour.build(full, OUT_DIR)
    print(f"wrote {out} ({out.stat().st_size // 1024} KB)")


if __name__ == "__main__":
    main()
