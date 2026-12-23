#!/usr/bin/env python3
"""UI v2's mic and Sonos buttons in the Apps drawer's own icon style (owner, 19 Dec 1:11 PM: "the bevel
is a bit too much. Can we mimic the button style of the apps? ... Just repurpose that design for both
the microphone and music icons").

The tiles are the drawer icons' own (tools/drawer-icons/, the watchOS round style: a top-to-bottom
gradient, the glass rim with its brighter top edge, the slight inner bevel), with the drawer glyph
taken off and a mic or a note put on in its place, white with a soft shadow as the drawer glyphs are:
  Sonos the dark Music tile with a note (the mic is frosted glass since 3:30 PM: ui_frost.c)
The glyph comes off by rebuilding each row's inside from its own gradient (the tiles are flat across
a row: only the rim changes along it); the rim and the edge's alpha are the drawer icon's pixels.
Glyphs: Material Symbols mic.svg and the note drawn for home (tools/material-symbols, pinned), through
make_vc_icons.py's rasterizer.

Drawn at 400 px, area-filtered to HOME_BTN_D (62) and written as RGB565A8 (4 x 4 dither, as the
drawer icons) to firmware/main/home_tiles.c. The keychain draws them 1:1: baked once, no per-frame work.

Run: companion/.venv-voice/bin/python tools/make_home_tiles.py [--preview DIR]   (numpy)"""
import re
import struct
import sys
import zlib
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import make_drawer_icons as di   # noqa: E402  (read_png, the dither)
import make_vc_icons as vi       # noqa: E402  (the SVG rasterizer, the pinned glyphs)

D = 62                                   # home_mic.h HOME_BTN_D (58 until 19 Dec 3:57 PM)
N = 400                                  # the drawer sources' size
OUT = ROOT / "firmware" / "main" / "home_tiles.c"
TILES = [   # C name, drawer tile, glyph svg, what it is
    ("home_tile_sonos", "music.png", "music_note.svg", "Sonos: the Music tile with a note"),
    ("home_tile_sonos_on", "music.png", "music_note.svg", "Sonos playing: the conic gradient tile, the same note"),
]
# While Sonos plays (owner, 22 Dec 3:42 PM): a conic gradient from 225 degrees (0 at the top, clockwise, as CSS),
# through these and back to the first; the drawer tile's own outline and the same white note
PLAYING = ["#5B7CFA", "#8A4FE0", "#E06BC8", "#FF9A9E", "#5B7CFA"]
PLAYING_FROM = 225.0


def conic_tile(img):
    """The drawer tile's outline (alpha) filled with PLAYING's conic gradient."""
    out = img.copy()
    yy, xx = np.mgrid[0:N, 0:N]
    c = (N - 1) / 2
    ang = (np.degrees(np.arctan2(xx - c, c - yy)) - PLAYING_FROM) % 360 / 360   # 0..1 from 225 degrees, clockwise
    stops = np.array([[int(h[i:i + 2], 16) for i in (1, 3, 5)] for h in PLAYING], float)
    pos = ang * (len(stops) - 1)
    i = np.minimum(pos.astype(int), len(stops) - 2)
    t = (pos - i)[..., None]
    out[..., :3] = stops[i] * (1 - t) + stops[i + 1] * t
    return out
GLYPH_H = 0.50                           # the glyph's height, of the tile's (the drawer glyphs run ~0.5-0.6)
RIM = 10                                 # px at 400 kept from the drawer icon at the edge (rim + bevel)


def blank_tile(img):
    """The drawer tile with its glyph gone: each row's inside is that row's own colour, taken just
    inside the rim on both sides (where no drawer glyph reaches); rim and alpha stay as drawn."""
    out = img.copy()
    yy, xx = np.mgrid[0:N, 0:N]
    r = np.hypot(xx - (N - 1) / 2, yy - (N - 1) / 2)
    inside = r < N / 2 - RIM
    for y in range(N):
        cols = np.nonzero(inside[y])[0]
        if not len(cols):
            continue
        a, b = cols[0] + 2, cols[-1] - 2
        c = (img[y, a, :3] + img[y, b, :3]) / 2
        out[y, cols, :3] = c
    return out


def glyph_mask(svg_name, size_px):
    svg = (vi.SRC / svg_name).read_text()
    vb = [float(v) for v in re.search(r'viewBox="([^"]+)"', svg).group(1).split()]
    polys = vi.flatten(re.search(r' d="([^"]+)"', svg).group(1))
    ys = [p[1] for poly in polys for p in poly]
    em = size_px * vb[2] / (max(ys) - min(ys))   # so the glyph's own height is size_px
    old = vi.SS
    vi.SS = 4                                    # 4x4 at 400 px, more than 16x16 at 58
    try:
        m = vi.raster(polys, N, em, vb)
    finally:
        vi.SS = old
    return np.array(m, float).reshape(N, N) / 255


def box_blur(m, r):
    k = np.ones(2 * r + 1) / (2 * r + 1)
    for ax in (0, 1):
        m = np.apply_along_axis(lambda v: np.convolve(v, k, mode="same"), ax, m)
    return m


def compose(tile, mask):
    """The drawer glyphs' look: white running a touch cooler to the bottom, a soft shadow below."""
    out = tile.copy()
    sh = np.roll(box_blur(mask, 9), 7, axis=0) * 0.30
    rgb = out[..., :3] * (1 - sh[..., None])
    top, bot = np.array([250, 251, 252.0]), np.array([238, 240, 246.0])
    ys = np.nonzero(mask.max(1) > 0)[0]
    t = np.clip((np.arange(N) - ys[0]) / max(1, ys[-1] - ys[0]), 0, 1)[:, None, None]
    white = top * (1 - t) + bot * t
    out[..., :3] = rgb * (1 - mask[..., None]) + white * mask[..., None]
    return out


def area_matrix(n, m):
    """m x n weights: each output pixel the average of the source it covers (fractional edges)."""
    W = np.zeros((m, n))
    s = n / m
    for i in range(m):
        a, b = i * s, (i + 1) * s
        for j in range(int(a), min(n, int(np.ceil(b)))):
            W[i, j] = min(b, j + 1) - max(a, j)
    return W / s


def to_d(img):
    W = area_matrix(N, D)
    al = img[..., 3] / 255
    pm = [W @ (img[..., c] * al) @ W.T for c in range(3)]
    a = W @ al @ W.T
    rgb = np.dstack([np.where(a > 0, p / np.maximum(a, 1e-6), 0) for p in pm])
    return rgb, a * 255


def rgb565a8(rgb, alpha):
    d = np.tile(di.BAYER, (D // 4 + 1, D // 4 + 1))[:D, :D, None]
    step = np.array([8.0, 4.0, 8.0])
    q = np.clip(np.floor(rgb / step + 0.5 + d), 0, [31, 63, 31]).astype(np.uint16)
    px = ((q[..., 0] << 11) | (q[..., 1] << 5) | q[..., 2]).astype("<u2")
    return px.tobytes() + np.clip(np.round(alpha), 0, 255).astype(np.uint8).tobytes()


def png(path, rgba):
    h, w, _ = rgba.shape
    raw = b"".join(b"\0" + rgba[y].astype(np.uint8).tobytes() for y in range(h))
    def chunk(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def build(preview=None):
    for name, want in vi.PINNED.items():
        got = __import__("hashlib").sha256((vi.SRC / name).read_bytes()).hexdigest()
        if got != want:
            sys.exit(f"{name}: sha256 {got}, pinned {want}")
    lines = ["// home_tiles.c: made by tools/make_home_tiles.py from the Apps drawer icons (tools/drawer-icons)",
             "// and Material Symbols glyphs (tools/material-symbols). Do not edit: run the script.",
             '#include "home_tiles.h"', ""]
    for cname, tile, glyph, what in TILES:
        img = di.read_png(ROOT / "tools" / "drawer-icons" / tile).astype(float)
        if img.shape[2] == 3:
            img = np.dstack([img, np.full(img.shape[:2], 255.0)])
        base = conic_tile(img) if cname.endswith("_on") else blank_tile(img)
        full = compose(base, glyph_mask(glyph, GLYPH_H * N))
        rgb, al = to_d(full)
        b = rgb565a8(rgb, al)
        if preview:
            png(Path(preview) / f"{cname}.png", np.dstack([np.clip(np.round(rgb), 0, 255), np.round(al)]))
        lines.append(f"// {what}: {tile} + {glyph}, {D} x {D} RGB565A8")
        lines.append(f"static const uint8_t {cname}_px[{len(b)}] = {{")
        lines += ["    " + ",".join(str(x) for x in b[i:i + 24]) + "," for i in range(0, len(b), 24)]
        lines.append("};")
        lines.append(f"const lv_image_dsc_t {cname} = {{")
        lines.append(f"    .header = {{ .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565A8, .w = {D}, .h = {D}, .stride = {D * 2} }},")
        lines.append(f"    .data_size = sizeof({cname}_px),")
        lines.append(f"    .data = {cname}_px,")
        lines.append("};")
        lines.append("")
    text = "\n".join(lines)
    if "--check" in sys.argv:
        if OUT.read_text() != text:
            sys.exit("home_tiles.c is out of date: run tools/make_home_tiles.py")
        return
    OUT.write_text(text)
    print(f"wrote {OUT}")


if __name__ == "__main__":
    pv = sys.argv[sys.argv.index("--preview") + 1] if "--preview" in sys.argv else None
    build(pv)
