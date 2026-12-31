#!/usr/bin/env python3
"""Save what the keychain's display shows now as a PNG.
Loads the token from the companion config itself; never prints it.
Usage: tools/puffs_screen.py out.png [--host 192.168.1.50] [--round]
       tools/puffs_screen.py --via-bridge     the keychain sends it to the bridge at its next check-in
                                               (this Mac can't always reach it); saved under ~/.cache/puffs/screens/"""
import argparse, json, os, struct, sys, urllib.request, zlib
from pathlib import Path
import sys as _sys
_sys.path.insert(0, str(__import__('pathlib').Path(__file__).resolve().parent))
import alert_guard  # noqa: E402
import puffs_sign  # noqa: E402  (signed requests to the keychain)
import puffs_host  # noqa: E402  (the saved address first)

ap = argparse.ArgumentParser()
ap.add_argument("out", nargs="?")
ap.add_argument("--host", default=None)
ap.add_argument("--round", action="store_true", help="black outside the round glass")
ap.add_argument("--via-bridge", action="store_true", help="ask through the bridge: Puffs sends it at its next check-in")
ap.add_argument("--screen", default="", help="with --via-bridge: wake Puffs and open this screen first (home, pals, gallery, "
                "music, chat, settings, apps, alerts, guide, watching; drawtest: the sample GIF made into an animated "
                "drawing, after tools/puffs_draw_test.py); never 9:30 PM-7 AM")
ap.add_argument("--fb", action="store_true", help="what was flushed to the panel (needs show \"fbtrace on\" first)")
a = ap.parse_args()
a.host = a.host or puffs_host.keychain_host()
if alert_guard.hold():   # a real alert is up: never hidden by --screen, never in a test picture (28 Dec)
    sys.exit(alert_guard.hold())
cfg = json.loads(Path("~/.config/puffs/config.json").expanduser().read_text())
token = os.environ.get("PUFFS_TOKEN") or cfg.get("token", "")
ROOT = Path(__file__).resolve().parents[1]


def round_png(path):
    """Black outside the round glass, in place (Pillow when there, else left square)."""
    try:
        from PIL import Image, ImageDraw
    except ImportError:
        return
    im = Image.open(path).convert("RGB")
    m = Image.new("L", im.size)
    ImageDraw.Draw(m).ellipse((0, 0, im.size[0] - 1, im.size[1] - 1), fill=255)
    out = Image.new("RGB", im.size)
    out.paste(im, (0, 0), m)
    out.save(path)
    # and a small JPEG as base64 beside it, for the project thread (which can't read this Mac's files)
    import base64, io
    b = io.BytesIO()
    out.resize((233, 233), Image.LANCZOS).save(b, "JPEG", quality=45, optimize=True)
    Path(str(path)[:-4] + ".jpg.b64").write_text(base64.b64encode(b.getvalue()).decode())


if a.via_bridge:   # owner, 23 Dec 10:57 AM: Claude can look at the screen without asking
    import time
    base = f"http://127.0.0.1:{cfg.get('bridge_port', 8765)}/api/shot"
    ask = base + (f"?screen={a.screen}" if a.screen else "")
    try:
        with urllib.request.urlopen(puffs_sign.request(ask, token, b"", "POST"), timeout=10) as r:
            sid = json.load(r)["id"]
        print("asked; Puffs sends it at its next check-in (it has to be awake, not resting)...", flush=True)
        for _ in range(150 if a.screen == "drawtest" else 60):   # the drawing test takes a minute or more
            time.sleep(2)
            with urllib.request.urlopen(puffs_sign.request(base, token), timeout=10) as r:
                st = json.load(r)
            if st.get("done") and st["done"].get("id") == sid:
                # a copy in the repo's build/screens (the bridge can't write there), black outside the round glass
                src = Path(st["done"]["path"])
                out = Path(a.out) if a.out else ROOT / "build" / "screens" / f"{a.screen or 'now'}-{src.stem[6:]}.png"
                out.parent.mkdir(parents=True, exist_ok=True)
                out.write_bytes(src.read_bytes())
                round_png(out)
                sys.exit(print(f"saved {out}"))
            if not st.get("want"):
                break
    except Exception as e:
        sys.exit(f"couldn't ask the bridge: {e}")
    sys.exit("no screenshot came: Puffs didn't check in (resting, or Wi-Fi off)")
if not a.out:
    ap.error("out.png is needed (or --via-bridge)")
req = puffs_sign.request(f"http://{a.host}/api/screen" + ("?fb=1" if a.fb else ""), token)
try:
    with urllib.request.urlopen(req, timeout=20) as r:
        w, h, st = int(r.headers["X-Width"]), int(r.headers["X-Height"]), int(r.headers["X-Stride"])
        raw = r.read()
except Exception as e:
    sys.exit(f"couldn't take a screenshot: {e}")
rows = bytearray()
cx, cy, rad = (w - 1) / 2, (h - 1) / 2, w / 2
for y in range(h):
    rows.append(0)
    line = raw[y * st:y * st + w * 2]
    for x in range(w):
        p = line[2 * x] | (line[2 * x + 1] << 8)
        if a.round and (x - cx) ** 2 + (y - cy) ** 2 > rad * rad:
            rows += b"\0\0\0"
            continue
        r5, g6, b5 = p >> 11, (p >> 5) & 63, p & 31
        rows += bytes(((r5 << 3) | (r5 >> 2), (g6 << 2) | (g6 >> 4), (b5 << 3) | (b5 >> 2)))
def chunk(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + chunk(b"IEND", b"")
Path(a.out).write_bytes(png)
print(f"saved {a.out} ({w}x{h})")
