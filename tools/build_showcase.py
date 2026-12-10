#!/usr/bin/env python3
"""Build guide.html: the Puffs Keychain showcase page (Apple-style: one idea per
section, usefulness first, the tech at the bottom). docs/GUIDE.md stays the
full text manual.

    python3 tools/build_showcase.py                       # docs/guide.html, our own pals
    python3 tools/build_showcase.py --pals PALS.json --shots DIR --out FILE

Every picture is written into the page, so it's one file that opens anywhere.
--pals is a JSON list of {"name", "file", "line"} for the "Meet the pals" row;
--shots is a folder of keychain screenshots (466 x 466 PNG) named like the
SHOTS keys below; a missing one falls back to the drawn picture in
docs/guide-images/. No third-party Python packages needed.
"""
import argparse
import base64
import html
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DOCS = ROOT / "docs"
IMG = DOCS / "guide-images"

OWN_PALS = [
    {"name": "Tansy", "file": str(IMG / "tansy-idle.webp"), "line": "A curious little fox."},
    {"name": "Flurry", "file": str(IMG / "flurry-idle.webp"), "line": "A snowman who never melts."},
    {"name": "Juniper", "file": str(IMG / "juniper-idle.webp"), "line": "A reindeer with places to be."},
]
# screenshot name -> the drawn stand-in in docs/guide-images/
SHOTS = {
    "home": "home.jpg", "listening": "listening.jpg", "chat": "chat.jpg", "weather": None,
    "watching": "watch-card.jpg", "apps": "apps.jpg", "settings": "settings.jpg", "pals": "pals.jpg",
}
MIME = {".png": "image/png", ".jpg": "image/jpeg", ".jpeg": "image/jpeg", ".webp": "image/webp", ".gif": "image/gif"}


def data_uri(path) -> str:
    p = Path(path)
    return f"data:{MIME[p.suffix.lower()]};base64," + base64.b64encode(p.read_bytes()).decode()


def shot(name, shots_dir):
    if shots_dir:
        for ext in (".png", ".webp", ".jpg"):
            p = Path(shots_dir) / f"{name}{ext}"
            if p.exists():
                return data_uri(p)
    if SHOTS.get(name):
        return data_uri(IMG / SHOTS[name])
    return ""


def screen(src, alt, cls=""):
    """A round keychain screen."""
    if not src:
        return ""
    return f'<div class="screen {cls}"><img src="{src}" alt="{html.escape(alt)}"></div>'


def page(pals, shots_dir) -> str:
    s = lambda n: shot(n, shots_dir)
    e = html.escape
    hero_pal = pals[0]
    pal_cards = "\n".join(
        f'<figure class="pal">{screen(data_uri(p["file"]), p["name"])}'
        f'<figcaption><b>{e(p["name"])}</b><span>{e(p["line"])}</span></figcaption></figure>'
        for p in pals)
    highlights = [
        ("Just ask", "Press the side button or say “Hey Muse”."),
        ("Weather", "A full forecast, right in the chat."),
        ("Watching", "It keeps an eye on mail and to-dos."),
        ("Private", "Your voice turns into text on your own Mac."),
        ("Pals", "Little characters with real personality."),
    ]
    hl = "\n".join(f'<li><b>{e(a)}</b><span>{e(b)}</span></li>' for a, b in highlights)

    def feature(kicker, title, body, img, flip=False, extra=""):
        return f'''
<section class="feature{' flip' if flip else ''}">
  <div class="copy">
    <p class="kicker">{kicker}</p>
    <h2>{title}</h2>
    {body}
    {extra}
  </div>
  <div class="art">{img}</div>
</section>'''

    specs = [
        ("Display", "1.75-inch round AMOLED touchscreen, 466 × 466"),
        ("Brains", "ESP32-S3: two cores, Wi-Fi, 8 MB PSRAM"),
        ("Listening", "Two microphones, wake word heard on the keychain itself"),
        ("Sound", "Built-in speaker"),
        ("Sensors", "Motion sensor: pick it up to wake it, double-tap the case"),
        ("Storage", "microSD (32 GB, FAT32) for pals and chat history"),
        ("Battery", "320 mAh LiPo, USB-C charging, stops at 4.1 V to stay healthy"),
        ("Brain", "Claude, through the Mac bridge on your Mac"),
        ("Speech to text", "whisper.cpp, on your Mac"),
        ("Parts", "About $85: the Waveshare board and case, a battery and a microSD card"),
    ]
    spec_rows = "\n".join(f"<tr><th>{e(a)}</th><td>{e(b)}</td></tr>" for a, b in specs)
    controls = [
        ("Press the side button", "Start talking. Press again to send, or to cancel."),
        ("Say “Hey Muse”", "The same, hands-free (Settings › Sound › Wake word)."),
        ("Swipe down", "Open Chat: every conversation, newest at the bottom."),
        ("Swipe up", "Open Apps. In Chat, swipe up from the bottom to close it."),
        ("Tap the pal", "Hearts."),
        ("Pick it up", "Wakes it, like a watch."),
    ]
    control_rows = "\n".join(f"<tr><th>{e(a)}</th><td>{e(b)}</td></tr>" for a, b in controls)

    return f'''<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Puffs Keychain</title>
<style>
:root {{ --ink:#1d1d1f; --muted:#6e6e73; --bg:#fbfbfd; --dark:#000; --line:#d2d2d7; --accent:#2997ff; }}
* {{ box-sizing:border-box; }}
body {{ margin:0; font-family:-apple-system, BlinkMacSystemFont, "SF Pro Display", Inter, "Helvetica Neue", Arial, sans-serif;
       color:var(--ink); background:var(--bg); -webkit-font-smoothing:antialiased; }}
.wrap {{ max-width:1040px; margin:0 auto; padding:0 24px; }}
nav {{ position:sticky; top:0; z-index:5; background:rgba(251,251,253,.8); backdrop-filter:saturate(180%) blur(20px);
       border-bottom:1px solid rgba(0,0,0,.08); }}
nav .wrap {{ display:flex; align-items:center; gap:28px; height:48px; font-size:13px; }}
nav b {{ font-size:19px; margin-right:auto; letter-spacing:-.01em; }}
nav a {{ color:var(--ink); text-decoration:none; opacity:.8; }}
.hero {{ background:var(--dark); color:#f5f5f7; text-align:center; padding:72px 0 0; overflow:hidden; }}
.hero h1 {{ font-size:clamp(48px, 8vw, 88px); margin:0; letter-spacing:-.03em; font-weight:700; }}
.hero p {{ font-size:clamp(22px, 3vw, 30px); margin:10px 0 0; color:#a1a1a6; font-weight:600; letter-spacing:-.01em; }}
.hero .screen {{ width:min(420px, 80vw); margin:48px auto 0; transform:translateY(12%); }}
.screen {{ aspect-ratio:1; border-radius:50%; overflow:hidden; background:#000;
          box-shadow:0 0 0 10px #1c1c1e, 0 0 0 12px #3a3a3c, 0 30px 60px rgba(0,0,0,.35); }}
.screen img {{ width:100%; height:100%; object-fit:cover; display:block; }}
.highlights {{ background:#f5f5f7; padding:56px 0; }}
.highlights h2 {{ font-size:40px; margin:0 0 28px; letter-spacing:-.02em; }}
.highlights ul {{ list-style:none; margin:0; padding:0; display:grid; grid-template-columns:repeat(auto-fit, minmax(180px, 1fr)); gap:16px; }}
.highlights li {{ background:#fff; border-radius:18px; padding:22px; }}
.highlights b {{ display:block; font-size:21px; margin-bottom:6px; }}
.highlights span {{ color:var(--muted); font-size:15px; line-height:1.4; }}
.pals {{ background:var(--dark); color:#f5f5f7; padding:96px 0; text-align:center; }}
.pals h2, .feature h2, .family h2 {{ font-size:clamp(36px, 5.5vw, 56px); margin:0; letter-spacing:-.025em; line-height:1.07; }}
.pals .lede {{ color:#a1a1a6; font-size:21px; max-width:640px; margin:18px auto 56px; line-height:1.4; }}
.pal-row {{ display:grid; grid-template-columns:repeat(auto-fit, minmax(200px, 1fr)); gap:40px; }}
.pal .screen {{ width:100%; max-width:240px; margin:0 auto; }}
.pal figcaption {{ margin-top:22px; }}
.pal b {{ display:block; font-size:21px; }}
.pal span {{ color:#a1a1a6; font-size:15px; }}
.feature {{ display:grid; grid-template-columns:1.05fr 1fr; gap:56px; align-items:center; max-width:1040px; margin:0 auto;
           padding:104px 24px; border-bottom:1px solid var(--line); }}
.feature.flip .copy {{ order:2; }}
.kicker {{ color:#bf4800; font-weight:600; font-size:17px; margin:0 0 10px; }}
.feature p, .family p {{ font-size:19px; line-height:1.47; color:var(--muted); }}
.feature p b, .family p b {{ color:var(--ink); }}
.feature .art .screen {{ width:min(380px, 80vw); margin:0 auto; }}
.facts {{ display:flex; gap:32px; margin-top:26px; flex-wrap:wrap; }}
.facts div b {{ display:block; font-size:34px; letter-spacing:-.02em; color:var(--ink); }}
.facts div span {{ font-size:14px; color:var(--muted); }}
.family {{ background:#f5f5f7; padding:104px 0; text-align:center; }}
.family .cols {{ display:grid; grid-template-columns:repeat(auto-fit, minmax(260px, 1fr)); gap:20px; margin-top:44px; text-align:left; }}
.family .card {{ background:#fff; border-radius:22px; padding:30px; }}
.family .card h3 {{ font-size:24px; margin:0 0 8px; }}
.family .card p {{ font-size:17px; margin:0; }}
.family .card q {{ display:block; margin-top:14px; font-size:17px; color:var(--ink); font-style:italic; quotes:"“" "”"; }}
.tech {{ padding:96px 0 120px; }}
.tech h2 {{ font-size:40px; letter-spacing:-.02em; margin:0 0 8px; }}
.tech .lede {{ color:var(--muted); font-size:19px; margin:0 0 36px; }}
.tech h3 {{ font-size:22px; margin:44px 0 12px; }}
table {{ width:100%; border-collapse:collapse; font-size:16px; }}
th, td {{ text-align:left; padding:14px 0; border-top:1px solid var(--line); vertical-align:top; }}
th {{ width:32%; font-weight:600; padding-right:20px; }}
td {{ color:var(--muted); }}
.tech a {{ color:#0066cc; }}
footer {{ background:#f5f5f7; color:var(--muted); font-size:12px; padding:24px 0; }}
@media (max-width:760px) {{ .feature {{ grid-template-columns:1fr; padding:72px 24px; }} .feature.flip .copy {{ order:0; }} nav a {{ display:none; }} }}
</style>
</head>
<body>
<nav><div class="wrap"><b>Puffs Keychain</b><a href="#pals">Pals</a><a href="#ask">Ask</a><a href="#weather">Weather</a>
<a href="#watching">Watching</a><a href="#private">Privacy</a><a href="#tech">Tech specs</a></div></nav>

<header class="hero">
  <h1>Puffs Keychain</h1>
  <p>A little friend. Right on your keys.</p>
  {screen(data_uri(hero_pal["file"]), hero_pal["name"])}
</header>

<section class="highlights"><div class="wrap">
  <h2>Get the highlights.</h2>
  <ul>{hl}</ul>
</div></section>

<section class="pals" id="pals"><div class="wrap">
  <h2>Meet the pals.<br>Full of personality.</h2>
  <p class="lede">Each pal lives on the round screen in pure black. It breathes, blinks and listens.
  It gets to work while Puffs thinks, and dozes off when you put it down. Tap one and hearts float up.</p>
  <div class="pal-row">{pal_cards}</div>
</div></section>

{feature("Just ask", "Press. Ask.<br>That’s it.",
  "<p>Press the <b>side button</b> or say <b>“Hey Muse”</b> from across the room. A soft kalimba rises, "
  "a purple arc dances with your voice, and your words appear as you speak. Pause, and Puffs answers "
  "out loud in a sentence or two. Then just keep talking for a follow-up.</p>",
  screen(s("listening"), "Listening"), extra='<div class="facts"><div><b>1 press</b><span>or two words to start</span></div>'
  '<div><b>A few seconds</b><span>to the first word of an answer</span></div></div>')}

<span id="ask"></span>
{feature("Chat", "Every answer.<br>Right where you left it.",
  "<p>Swipe down for <b>Chat</b>: every conversation, with Puffs on the left and you on the right. "
  "It opens quietly, so you can read without it listening. It stays open until you swipe it away.</p>",
  screen(s("chat"), "Chat"), flip=True)}

<span id="weather"></span>
{feature("Weather", "The forecast.<br>At a glance.",
  "<p>Ask “What’s the weather?” and a full forecast card appears in the chat: right now, the next "
  "24 hours a swipe at a time, and the next five days. Puffs says the bit you need: "
  "<b>“52 and drizzly, so grab a jacket.”</b></p>",
  screen(s("weather"), "Weather card"))}

<span id="watching"></span>
{feature("Watching", "Keeps an eye out.<br>So you don’t have to.",
  "<p>Puffs looks through your mail and to-dos while you get on with your day, and the orange badge counts "
  "what needs you. Tap it and Puffs walks you through each one: say yes, no, or “later”.</p>"
  "<p><b>Tell it what to look out for.</b> “Let me know when the package email comes.” It sets up a "
  "watch, and you hear about it when it lands. It can write replies for you. They stay drafts: "
  "<b>Puffs never sends anything.</b></p>",
  screen(s("watching"), "Watching"), flip=True)}

<section class="family"><div class="wrap">
  <h2>Made for the whole family.</h2>
  <div class="cols">
    <div class="card"><h3>A best friend for you.</h3><p>Warm, quick and on your side. Direct when you need it,
      honest when an idea isn’t great, and never just telling you what you want to hear.</p>
      <q>Morning! It’s 44 and drizzly, so grab a jacket.</q></div>
    <div class="card"><h3>A fun uncle for the kids.</h3><p>Playful, patient and safe. Simple words, a fun
      “did you know”, and grown-up topics go to a grown-up.</p>
      <q>I’m brand new! I was made this December, and I love hanging out with you.</q></div>
    <div class="card"><h3>Honest about what it is.</h3><p>Ask if it’s real and it tells you: a friendly AI helper.
      It points kids back to the people who love them and never keeps secrets from parents.</p>
      <q>I’m an AI helper, not a person, but I’m really on your side.</q></div>
  </div>
</div></section>

<span id="private"></span>
{feature("Private by design", "Your voice.<br>Your Mac.",
  "<p>The wake word is heard on the keychain itself. Your speech turns into text on <b>your own Mac</b>, "
  "and only that text goes to Claude. There are no recordings in the cloud, and the keychain only talks to "
  "your Mac over your home Wi-Fi.</p>"
  "<p><b>Incognito</b> turns off every sound with one tap: no chimes, no voice.</p>",
  screen(s("apps"), "Apps and Incognito"))}

{feature("Battery", "Naps when you don’t need it.<br>Wakes when you do.",
  "<p>Put it down and the pal dozes off, the screen dims and little z’s drift up. On battery, the screen "
  "soon goes dark except for a small green dot, so you know it’s still there and still listening for "
  "the wake word. <b>Pick it up</b> and it wakes with a wave.</p>",
  screen(s("home"), "Home"), flip=True,
  extra='<div class="facts"><div><b>USB-C</b><span>gentle charging</span></div><div><b>4.1 V</b><span>full, to keep the battery healthy</span></div></div>')}

{feature("Little touches", "Thoughtful.<br>Down to the chime.",
  "<p>A soft kalimba starts each conversation and the same notes going down end it. Nothing chimes in between. "
  "<b>Settings</b> has brightness, Dark mode, volume (never below 10%), the voice Puffs speaks with, and the wake word.</p>",
  screen(s("settings"), "Settings"))}

<section class="tech" id="tech"><div class="wrap">
  <h2>Tech specs.</h2>
  <p class="lede">A personal project, built from three parts with no soldering. Everything else is open in the repo.</p>
  <table>{spec_rows}</table>
  <h3>Controls</h3>
  <table>{control_rows}</table>
  <h3>Go deeper</h3>
  <table>
    <tr><th>The full manual</th><td><a href="GUIDE.md">GUIDE.md</a> (or <a href="manual.html">with pictures</a>): every screen, setting and gesture, building it, flashing it, setting up the Mac bridge and fixing problems.</td></tr>
    <tr><th>Building it</th><td><a href="../BUILDING.md">BUILDING.md</a>: firmware, the wake word, making your own pals.</td></tr>
  </table>
</div></section>

<footer><div class="wrap">Puffs Keychain is a personal project, not a product. Claude is made by Anthropic. The ESP32-S3 board is made by Waveshare.</div></footer>
</body>
</html>
'''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--pals", help="JSON list of {name, file, line}")
    ap.add_argument("--shots", help="folder of keychain screenshots (home.png, chat.png, weather.png, ...)")
    ap.add_argument("--out", default=str(DOCS / "guide.html"))
    a = ap.parse_args()
    pals = json.loads(Path(a.pals).read_text()) if a.pals else OWN_PALS
    out = Path(a.out)
    out.write_text(page(pals, a.shots))
    print(f"wrote {out} ({out.stat().st_size // 1024} KB)")


if __name__ == "__main__":
    main()
