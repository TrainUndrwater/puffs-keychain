#!/usr/bin/env python3
"""Crisp glyphs for Voice chat (beta) and home (owner, 19 Dec 11:32 AM: "The microphone icon on the screen
is pretty pixelated ... Do we use an icon library"). Material Symbols Rounded, filled (Apache-2.0,
pinned: tools/material-symbols/SOURCE.md), rasterized once here on the Mac to A8 alpha masks at the
exact pixel size each is drawn, written to firmware/main/vc_icons.c. The keychain draws them 1:1
with LVGL's A8 fast path, recoloured white: no scaling, no per-frame work.

Anti-aliasing: 16 x 16 samples per pixel, averaged. For a coverage mask that average is the exact
area covered, which is already linear (the white over the dark fill is blended by LVGL).

Run: python3 tools/make_vc_icons.py          (stdlib only)
     python3 tools/make_vc_icons.py --check  (fails if vc_icons.c is out of date)"""
import hashlib
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "tools" / "material-symbols"
OUT = ROOT / "firmware" / "main" / "vc_icons.c"
SS = 16

PINNED = {
    "mic.svg": "35668638b23e0e8f673968ae1c563d9d0018cfdd1a0fbf0443bdc0ead485d857",
    "arrow_upward.svg": "28f6a3032188778a7760394d22a91b0b85aa20395c7da20e091f36b51dc5d8b5",
    "keyboard_arrow_down.svg": "6539a5949b9a64b83f13f23e95c21f25715f140f7eac8c70f4560dc96fd6836e",
    "music_note.svg": "c5ea199ec6b0b02300f854a39ca0005e0be0256b51d35a0080b02f37fb20c850",   # drawn here in the same 960 grid (no download), see SOURCE.md
}
# music_note.svg: the home Sonos glass button's glyph (here) and its playing tile's (tools/make_home_tiles.py)
# C name, source, box size (px), the icon's own 24-unit em in px (its size), what uses it
ICONS = [
    ("vc_icon_mic", "mic.svg", 46, 46, "the mic on the glass buttons (home, Messages)"),   # 36/38 until the 84 px glass (27 Dec)
    ("vc_icon_note", "music_note.svg", 46, 46, "the note on home's Sonos glass button"),
    ("vc_icon_arrow", "arrow_upward.svg", 30, 36, "the send arrow"),
]


def tokens(d):
    for m in re.finditer(r"[MmLlHhVvQqTtCcSsZz]|-?(?:\d+\.?\d*|\.\d+)(?:e-?\d+)?", d):
        yield m.group(0)


def flatten(d):
    """SVG path data -> list of closed polygons [(x, y), ...] (curves cut into 24 pieces)."""
    polys, cur = [], []
    x = y = sx = sy = 0.0
    lc = None   # the last control point (for T / S)
    cmd = None
    it = list(tokens(d))
    i = 0

    def num():
        nonlocal i
        v = float(it[i]); i += 1
        return v

    def quad(p0, p1, p2):
        for k in range(1, 25):
            t = k / 24
            cur.append(((1-t)**2*p0[0] + 2*(1-t)*t*p1[0] + t*t*p2[0], (1-t)**2*p0[1] + 2*(1-t)*t*p1[1] + t*t*p2[1]))

    def cubic(p0, p1, p2, p3):
        for k in range(1, 25):
            t = k / 24; u = 1 - t
            cur.append((u**3*p0[0] + 3*u*u*t*p1[0] + 3*u*t*t*p2[0] + t**3*p3[0],
                        u**3*p0[1] + 3*u*u*t*p1[1] + 3*u*t*t*p2[1] + t**3*p3[1]))

    while i < len(it):
        if it[i].isalpha():
            cmd = it[i]; i += 1
        rel = cmd.islower()
        c = cmd.upper()
        ox, oy = (x, y) if rel else (0.0, 0.0)
        if c == "Z":
            if cur: polys.append(cur)
            cur = []; x, y = sx, sy; lc = None
            continue
        if c == "M":
            if cur: polys.append(cur)
            x, y = ox + num(), oy + num(); sx, sy = x, y
            cur = [(x, y)]; lc = None
            cmd = "l" if rel else "L"
        elif c == "L":
            x, y = ox + num(), oy + num(); cur.append((x, y)); lc = None
        elif c == "H":
            x = ox + num(); cur.append((x, y)); lc = None
        elif c == "V":
            y = oy + num(); cur.append((x, y)); lc = None
        elif c in "QT":
            if c == "Q":
                c1 = (ox + num(), oy + num())
            else:
                c1 = (2*x - lc[0], 2*y - lc[1]) if lc and lc[2] == "q" else (x, y)
            p = (ox + num(), oy + num())
            quad((x, y), c1, p); lc = (c1[0], c1[1], "q"); x, y = p
        elif c in "CS":
            if c == "C":
                c1 = (ox + num(), oy + num())
            else:
                c1 = (2*x - lc[0], 2*y - lc[1]) if lc and lc[2] == "c" else (x, y)
            c2 = (ox + num(), oy + num()); p = (ox + num(), oy + num())
            cubic((x, y), c1, c2, p); lc = (c2[0], c2[1], "c"); x, y = p
        else:
            raise ValueError("path command " + cmd)
    if cur: polys.append(cur)
    return polys


def raster(polys, size, em, vb):
    """Nonzero fill, coverage 0..255, size x size; the icon's bbox centred, 24 units -> em px."""
    k = em / vb[2]
    xs = [p[0] for poly in polys for p in poly]; ys = [p[1] for poly in polys for p in poly]
    cx, cy = (min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2
    tp = [[((px - cx) * k + size / 2, (py - cy) * k + size / 2) for px, py in poly] for poly in polys]
    edges = []
    for poly in tp:
        for j in range(len(poly)):
            a, b = poly[j], poly[(j + 1) % len(poly)]
            if a[1] != b[1]:
                edges.append((a, b))
    acc = [0] * (size * size)
    n = size * SS
    for sy in range(n):
        yy = (sy + 0.5) / SS
        xing = []
        for a, b in edges:
            (x0, y0), (x1, y1) = a, b
            if (y0 <= yy < y1) or (y1 <= yy < y0):
                xing.append((x0 + (yy - y0) * (x1 - x0) / (y1 - y0), 1 if y1 > y0 else -1))
        xing.sort()
        wind = 0
        row = sy // SS
        for j in range(len(xing) - 1):
            wind += xing[j][1]
            if wind == 0:
                continue
            xa, xb = xing[j][0], xing[j + 1][0]
            s0 = max(0, int(xa * SS + 0.5)); s1 = min(n, int(xb * SS + 0.5))
            for sx in range(s0, s1):
                acc[row * size + sx // SS] += 1
    return [min(255, round(v * 255 / (SS * SS))) for v in acc]


def build():
    for name, want in PINNED.items():
        got = hashlib.sha256((SRC / name).read_bytes()).hexdigest()
        if got != want:
            sys.exit(f"{name}: sha256 {got}, pinned {want} (see SOURCE.md)")
    out = ["// vc_icons.c: made by tools/make_vc_icons.py from Material Symbols Rounded (Apache-2.0,",
           "// tools/material-symbols/SOURCE.md). Do not edit: run the script. A8 masks drawn 1:1, recoloured.",
           '#include "vc_icons.h"', ""]
    for cname, src, size, em, what in ICONS:
        svg = (SRC / src).read_text()
        vb = [float(v) for v in re.search(r'viewBox="([^"]+)"', svg).group(1).split()]
        d = re.search(r' d="([^"]+)"', svg).group(1)
        px = raster(flatten(d), size, em, vb)
        out.append(f"// {what}: {src}, {size} x {size}")
        out.append(f"static const uint8_t {cname}_px[{size * size}] = {{")
        for r in range(size):
            out.append("    " + ",".join(f"{v}" for v in px[r * size:(r + 1) * size]) + ",")
        out.append("};")
        out.append(f"const lv_image_dsc_t {cname} = {{")
        out.append(f"    .header = {{ .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = {size}, .h = {size}, .stride = {size} }},")
        out.append(f"    .data_size = {size * size},")
        out.append(f"    .data = {cname}_px,")
        out.append("};")
        out.append("")
    return "\n".join(out)


if __name__ == "__main__":
    text = build()
    if "--check" in sys.argv:
        sys.exit(0 if OUT.read_text() == text else "vc_icons.c is out of date: run tools/make_vc_icons.py")
    OUT.write_text(text)
    print("wrote", OUT)
