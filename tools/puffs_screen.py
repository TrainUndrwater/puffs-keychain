#!/usr/bin/env python3
"""Save what the keychain's display shows now as a PNG.
Loads the token from the companion config itself; never prints it.
Usage: tools/puffs_screen.py out.png [--host 10.0.4.191] [--round]"""
import argparse, json, os, struct, sys, urllib.request, zlib
from pathlib import Path
import sys as _sys
_sys.path.insert(0, str(__import__('pathlib').Path(__file__).resolve().parent))
import puffs_sign  # noqa: E402  (signed requests to the keychain)

ap = argparse.ArgumentParser()
ap.add_argument("out")
ap.add_argument("--host", default="10.0.4.191")
ap.add_argument("--round", action="store_true", help="black outside the round glass")
ap.add_argument("--fb", action="store_true", help="what was flushed to the panel (needs show \"fbtrace on\" first)")
a = ap.parse_args()
cfg = json.loads(Path("~/.config/puffs/config.json").expanduser().read_text())
token = os.environ.get("PUFFS_TOKEN") or cfg.get("token", "")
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
