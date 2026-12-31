#!/usr/bin/env python3
"""The Apps drawer icons (six, plus Guide since 19 Dec 1:52 PM), watchOS style (owner, 19 Dec 7:41 AM: "Let's try the watchOS variant";
mockup (not in the repository), project files
firmware/mockups/drawer-icons-ios/). Round tiles, soft top-to-bottom gradient, white glyph with a light
shadow, glass rim and top sheen. The Faces tile is Pip, the same art as the Mac app icon (mac/AppIcon.png).
Haptics went teal so two purples don't sit side by side.

Sources: tools/drawer-icons/<name>.png, 400 x 400 RGBA, drawn once from SVG (generator in the project
files, src/icons.py). This script, run once on the Mac, area-filters them to 92 x 92 (owner, 21 Dec 12:53 PM:
two rows of six, 92 px icons; was 4:1 to 100) and writes
RGB565 + 8-bit alpha with a 4 x 4 ordered dither (565 bands the gradients without it) into the
existing pixel arrays: icon_chat / icon_settings / icon_pals in app_icons.c, icon_haptics.c,
icon_music.c, icon_cameras.c, icon_guide.c, and sets those icons' lv_image_dsc_t sizes. Everything else in
those files (icon_watch, icon_thumb_36) is left as it is. Nothing is scaled on the keychain: drawn 1:1.
Haptics and Live left the drawer (21 Dec 12:53 PM): their files stay as they were, unreferenced.

NOTE: tools/make_icons.py, make_haptics_icon.py, make_music_icon.py and make_cameras_icon.py still
write the old drawer icons. Run this script after any of them.

Run: companion/.venv-voice/bin/python tools/make_drawer_icons.py   (stdlib + numpy only)"""
import re, struct, sys, zlib
from pathlib import Path
import numpy as np

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "tools" / "drawer-icons"
FW = ROOT / "firmware" / "main"
TARGETS = {   # icon name -> the C file that holds its pixel array
    "chat": "app_icons.c", "settings": "app_icons.c", "pals": "app_icons.c",
    "music": "icon_music.c", "cameras": "icon_cameras.c",
    "guide": "icon_guide.c",   # Guide QR app (owner, 19 Dec 1:52 PM)
    "gallery": "icon_gallery.c",   # Gallery (owner, 22 Dec 5:40 PM; tools/make_gallery_icon.py)
    "notes": "icon_notes.c",   # voice notes
    "alerts": "icon_alerts.c",   # Alerts (29 Dec; tools/make_alerts_icon.py)
    "force": "icon_force.c",   # Force (29 Dec; tools/make_force_icon.py)
}
S = 100


def read_png(path):
    """8-bit RGBA (or RGB), non-interlaced PNG -> float array (h, w, 4)."""
    d = path.read_bytes()
    assert d[:8] == b"\x89PNG\r\n\x1a\n", path
    pos, idat, hdr = 8, b"", None
    while pos < len(d):
        n, typ = struct.unpack(">I4s", d[pos:pos + 8])
        body = d[pos + 8:pos + 8 + n]
        if typ == b"IHDR": hdr = struct.unpack(">IIBBBBB", body)
        elif typ == b"IDAT": idat += body
        pos += 12 + n
    w, h, depth, ctype, _, _, interlace = hdr
    assert depth == 8 and ctype in (2, 6) and interlace == 0, (path, hdr)
    bpp = 4 if ctype == 6 else 3
    raw = zlib.decompress(idat)
    stride = w * bpp
    out = np.zeros((h, stride), np.uint8)
    prev = np.zeros(stride, np.int32)
    for y in range(h):
        f = raw[y * (stride + 1)]
        line = np.frombuffer(raw, np.uint8, stride, y * (stride + 1) + 1).astype(np.int32)
        cur = np.zeros(stride, np.int32)
        if f == 0: cur = line
        elif f == 2: cur = (line + prev) & 255
        else:
            for x in range(stride):
                a = cur[x - bpp] if x >= bpp else 0
                b = prev[x]
                c = prev[x - bpp] if x >= bpp else 0
                if f == 1: p = a
                elif f == 3: p = (a + b) >> 1
                else:
                    pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                    p = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                cur[x] = (line[x] + p) & 255
        out[y] = cur
        prev = cur
    img = out.reshape(h, w, bpp).astype(float)
    if bpp == 3: img = np.dstack([img, np.full((h, w), 255.0)])
    return img


def area_weights(n_in, n_out):
    """(n_out, n_in): each output pixel the mean of the input it covers, partial pixels by their share."""
    w = np.zeros((n_out, n_in))
    k = n_in / n_out
    for i in range(n_out):
        a, b = i * k, (i + 1) * k
        for j in range(int(a), min(n_in, int(np.ceil(b)))):
            w[i, j] = min(b, j + 1) - max(a, j)
    return w / k


def to_size(img):
    """Area filter with premultiplied alpha, so edges keep their own colour on black and white."""
    h, w, _ = img.shape
    assert h == w, img.shape
    a = img[..., 3:4] / 255
    pm = np.dstack([img[..., :3] * a, a[..., 0]])
    m = area_weights(h, S)
    pm = np.einsum("ij,jkc,lk->ilc", m, pm, m)
    al = pm[..., 3]
    rgb = np.where(al[..., None] > 0, pm[..., :3] / np.maximum(al[..., None], 1e-6), 0)
    return rgb, al * 255


BAYER = np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]], float) / 16 - 0.5


def rgb565a8(rgb, alpha):
    d = np.tile(BAYER, (S // 4, S // 4))[..., None]
    step = np.array([8.0, 4.0, 8.0])                       # one 565 level, per channel
    q = np.clip(np.floor(rgb / step + 0.5 + d), 0, [31, 63, 31]).astype(np.uint16)
    px = ((q[..., 0] << 11) | (q[..., 1] << 5) | q[..., 2]).astype("<u2")
    return px.tobytes() + np.clip(np.round(alpha), 0, 255).astype(np.uint8).tobytes()


def c_array(name, b):
    rows = ["  " + ",".join(str(x) for x in b[i:i + 24]) + "," for i in range(0, len(b), 24)]
    return f"static const uint8_t icon_{name}_px[] = {{\n" + "\n".join(rows) + "\n};"


def main():
    for name, fn in TARGETS.items():
        rgb, al = to_size(read_png(SRC / f"{name}.png"))
        b = rgb565a8(rgb, al)
        assert len(b) == S * S * 3
        path = FW / fn
        text = path.read_text()
        pat = re.compile(r"static const uint8_t icon_%s_px\[\] = \{.*?\n\};" % name, re.S)
        assert len(pat.findall(text)) == 1, (name, fn)
        text = pat.sub(lambda m: c_array(name, b), text)
        dsc = re.compile(r"(const lv_image_dsc_t icon_%s = \{ \.header = \{[^}]*?)\.w = \d+, \.h = \d+, \.stride = \d+ \}, \.data_size = \d+," % name)
        assert len(dsc.findall(text)) == 1, (name, "header")
        text = dsc.sub(lambda m: m.group(1) + f".w = {S}, .h = {S}, .stride = {S * 2} }}, .data_size = {S * S * 3},", text)
        path.write_text(text)
        print("ok", name, "->", fn)


if __name__ == "__main__":
    sys.exit(main())
