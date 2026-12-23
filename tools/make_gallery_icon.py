#!/usr/bin/env python3
"""tools/drawer-icons/gallery.png: the Gallery app's drawer icon (owner, 22 Dec 5:40 PM: "You find a drawer icon").
400 x 400 RGBA in the drawer's watchOS style (round tile, soft top-to-bottom gradient, rim, top sheen), a warm
orange-to-pink, with Lucide's "images" glyph in white over a light shadow. The glyph is Lucide's geometry
(lucide.dev, ISC licence; "images": a 16 x 16 rx 2 rect at 6,2, a circle r 2 at 12,8, the mountain line
m22 13 -1.296-1.296 a2.41 2.41 0 0 0-3.408 0 L11 18, and the back frame M18 22 H4 a2 2 0 0 1-2-2 V6), drawn
here as round-capped strokes on its 24-unit grid, so nothing is downloaded. Then make_drawer_icons.py.

Run: companion/.venv-voice/bin/python tools/make_gallery_icon.py   (stdlib + numpy only)"""
import struct, zlib
from pathlib import Path
import numpy as np

OUT = Path(__file__).resolve().parent / "drawer-icons" / "gallery.png"
N, SS = 400, 3                       # size, supersampling
TOP, BOT = (0xFF, 0xA4, 0x5C), (0xF2, 0x3A, 0x7E)   # warm orange to pink


def seg_d(px, py, a, b):
    ax, ay = a; bx, by = b
    vx, vy = bx - ax, by - ay
    t = np.clip(((px - ax) * vx + (py - ay) * vy) / max(vx * vx + vy * vy, 1e-9), 0, 1)
    return np.hypot(px - (ax + t * vx), py - (ay + t * vy))


def arc_pts(cx, cy, r, a0, a1, n=24):
    return [(cx + r * np.cos(a), cy + r * np.sin(a)) for a in np.linspace(a0, a1, n)]


def polyline_d(px, py, pts):
    d = np.full(px.shape, 1e9)
    for a, b in zip(pts, pts[1:]):
        d = np.minimum(d, seg_d(px, py, a, b))
    return d


def glyph_paths():
    """Lucide 'images' as polylines on its 24 grid."""
    r = 2
    rect = []   # 16 x 16 at (6, 2), rx 2
    rect += [(8, 2), (20, 2)] + arc_pts(20, 4, r, -np.pi / 2, 0)
    rect += [(22, 4), (22, 16)] + arc_pts(20, 16, r, 0, np.pi / 2)
    rect += [(20, 18), (8, 18)] + arc_pts(8, 16, r, np.pi / 2, np.pi)
    rect += [(6, 16), (6, 4)] + arc_pts(8, 4, r, np.pi, 1.5 * np.pi)
    circle = arc_pts(12, 8, 2, 0, 2 * np.pi, 40)
    # m22 13 -1.296-1.296 a2.41 2.41 0 0 0 -3.408 0 L11 18: the hill, its round top centred at (19, 13.40)
    p1 = (20.704, 11.704); p2 = (17.296, 11.704)
    cx, cy = 19.0, 11.704 + np.sqrt(2.41 ** 2 - 1.704 ** 2)
    a0, a1 = np.arctan2(p1[1] - cy, p1[0] - cx), np.arctan2(p2[1] - cy, p2[0] - cx)
    hill = [(22, 13), p1] + arc_pts(cx, cy, 2.41, a0, a1 if a1 < a0 else a1 - 2 * np.pi, 12) + [p2, (11, 18)]
    back = [(18, 22), (4, 22)] + arc_pts(4, 20, 2, np.pi / 2, np.pi) + [(2, 20), (2, 6)]
    return [rect, circle, hill, back]


def main():
    M = N * SS
    y, x = (np.mgrid[0:M, 0:M] + 0.5) / SS
    c = N / 2
    rr = np.hypot(x - c, y - c)
    R = N / 2 - 2
    tile = np.clip(R - rr + 0.5, 0, 1)
    t = (y / N)[..., None]
    rgb = np.array(TOP) * (1 - t) + np.array(BOT) * t
    # rim: a lighter ring at the edge, darker at the bottom; sheen: a soft light top half
    rim = np.clip(1 - np.abs(rr - (R - 5)) / 5, 0, 1)[..., None]
    rgb = rgb * (1 - 0.18 * rim) + 255 * 0.18 * rim * (1 - t)
    sheen = (np.clip(1 - np.hypot((x - c) / (R * 0.95), (y - c * 0.55) / (R * 0.6)), 0, 1) ** 1.5)[..., None]
    rgb = rgb + (255 - rgb) * 0.16 * sheen
    # the glyph: 24 units -> 200 px, centred, stroke 2.3 units (bold, like the other icons' filled glyphs)
    g = 200 / 24
    ox, oy = c - 12 * g, c - 12 * g + 4
    gx, gy = (x - ox) / g, (y - oy) / g
    d = np.min([polyline_d(gx, gy, p) for p in glyph_paths()], axis=0)
    ink = np.clip((1.15 - d) * g + 0.5, 0, 1)
    sd = np.min([polyline_d((x - ox) / g, (y - oy - 6) / g, p) for p in glyph_paths()], axis=0)
    shadow = (np.clip((2.2 - sd) * g / 8, 0, 1) * 0.22)[..., None]
    rgb = rgb * (1 - shadow)
    white = np.array((0xFF, 0xFF, 0xFF)) * (1 - 0.06 * t)   # a touch of grey at the bottom, as the others
    rgb = rgb * (1 - ink[..., None]) + white * ink[..., None]
    rgba = np.concatenate([rgb, 255 * tile[..., None]], axis=2)
    img = rgba.reshape(N, SS, N, SS, 4).mean(axis=(1, 3))
    img = np.clip(np.round(img), 0, 255).astype(np.uint8)
    raw = b"".join(b"\x00" + img[r].tobytes() for r in range(N))
    def chunk(k, b):
        return struct.pack(">I", len(b)) + k + b + struct.pack(">I", zlib.crc32(k + b) & 0xFFFFFFFF)
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", N, N, 8, 6, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))
    OUT.write_bytes(png)
    print("ok", OUT)


if __name__ == "__main__":
    main()
