#!/usr/bin/env python3
"""The Haptics lab app's drawer icon (16 Dec 5:58 PM mockup): the same squircle as tools/make_icons.py,
purple (#B07CFF to #6B3FE0) with a white zig-zag waveform, plus the 36 px thumb for its rating buttons.
Written to firmware/main/icon_haptics.c. Run: companion/.venv-voice/bin/python tools/make_haptics_icon.py"""
from pathlib import Path
import numpy as np

S, SS = 100, 4
N = S * SS
v = (np.arange(N) + 0.5) / N * 2 - 1
X, Y = np.meshgrid(v, v)
RR = 0.44
qx, qy = np.maximum(np.abs(X) - (1 - RR), 0), np.maximum(np.abs(Y) - (1 - RR), 0)
EDGE = np.maximum(np.maximum(np.abs(X), np.abs(Y)) - 1, np.hypot(qx, qy) - RR) * (np.hypot(qx, qy) > 0) + \
       (np.maximum(np.abs(X), np.abs(Y)) - 1) * (np.hypot(qx, qy) == 0)
inside = (EDGE <= 0).astype(float)


def hexc(h):
    return np.array([int(h[i:i + 2], 16) for i in (1, 3, 5)], float)


def blur(m, r):
    k = 2 * r + 1
    p = np.pad(m, r, mode='edge'); c = p.cumsum(0); c = np.vstack([np.zeros((1, c.shape[1])), c]); m2 = (c[k:] - c[:-k]) / k
    c = m2.cumsum(1); c = np.hstack([np.zeros((c.shape[0], 1)), c]); return (c[:, k:] - c[:, :-k]) / k


def base(top, bot):
    t = ((Y + 1) / 2)[..., None]
    img = hexc(top) * (1 - t) + hexc(bot) * t
    d = -EDGE * S / 2
    hi = ((d < 1.5) & (Y < -0.3)).astype(float) * np.clip((-Y - 0.3) / 0.3, 0, 1) * 0.45
    lo = ((d < 1.2) & (Y > 0.3)).astype(float) * np.clip((Y - 0.3) / 0.3, 0, 1) * 0.25
    img = img * (1 - hi[..., None]) + 255 * hi[..., None]
    return img * (1 - lo[..., None])


def put(img, mask, col):
    m = mask.astype(float)
    sh = blur(np.roll(m, int(0.035 * N), axis=0), int(0.03 * N)) * 0.22
    img = img * (1 - sh[..., None])
    return img * (1 - m[..., None]) + np.asarray(col, float) * m[..., None]


# a zig-zag waveform: a thick white polyline across the middle, peaks growing then shrinking
img = base('#B07CFF', '#6B3FE0')
pts = [(-0.62, 0.0), (-0.44, -0.16), (-0.27, 0.22), (-0.10, -0.44), (0.08, 0.44), (0.25, -0.26), (0.42, 0.14), (0.62, 0.0)]
def seg(ax, ay, bx, by, w):
    dx, dy = bx - ax, by - ay
    t = np.clip(((X - ax) * dx + (Y - ay) * dy) / (dx * dx + dy * dy), 0, 1)
    return np.hypot(X - (ax + t * dx), Y - (ay + t * dy)) <= w
wave = np.zeros_like(X, bool)
for (ax, ay), (bx, by) in zip(pts, pts[1:]):
    wave |= seg(ax, ay, bx, by, 0.055)
icon = put(img, wave, hexc('#FFFFFF'))

COVER = inside.reshape(S, SS, S, SS).mean((1, 3))
acc = (icon * inside[..., None]).reshape(S, SS, S, SS, 3).sum((1, 3))
n = inside.reshape(S, SS, S, SS).sum((1, 3))[..., None]
icon = np.where(n > 0, acc / np.maximum(n, 1), 0)
im = np.clip(np.round(icon), 0, 255).astype(np.uint16)
px = (((im[..., 0] >> 3) << 11) | ((im[..., 1] >> 2) << 5) | (im[..., 2] >> 3)).astype('<u2').tobytes()
b = px + np.clip(np.round(COVER * 255), 0, 255).astype(np.uint8).tobytes()
out = Path(__file__).resolve().parents[1] / "firmware/main/icon_haptics.c"
with open(out, "w") as f:
    f.write('// The Haptics app\'s drawer icon and thumb, rendered on the Mac by tools/make_haptics_icon.py\n'
            '// (same squircle as tools/make_icons.py). RGB565 + 8-bit alpha.\n#include "lvgl.h"\n\n'
            'static const uint8_t icon_haptics_px[] = {\n')
    for i in range(0, len(b), 24):
        f.write('  ' + ','.join(str(x) for x in b[i:i + 24]) + ',\n')
    f.write('};\n')
    f.write(f'const lv_image_dsc_t icon_haptics = {{ .header = {{ .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565A8, '
            f'.w = {S}, .h = {S}, .stride = {S * 2} }}, .data_size = {len(b)}, .data = icon_haptics_px }};\n')

# the thumb for the rating pills: A8 (recoloured on the device), 36 x 36, pointing up
T, TS = 36, 8
tv = (np.arange(T * TS) + 0.5) / (T * TS) * 2 - 1
TX, TY = np.meshgrid(tv, tv)
def rrect(x0, y0, x1, y1, r):
    qx = np.maximum(np.maximum(x0 + r - TX, TX - (x1 - r)), 0)
    qy = np.maximum(np.maximum(y0 + r - TY, TY - (y1 - r)), 0)
    return np.hypot(qx, qy) <= r
fist = rrect(-0.30, -0.10, 0.78, 0.86, 0.22)
thumb = rrect(-0.30, -0.88, 0.12, 0.20, 0.20)
cuff = rrect(-0.86, -0.06, -0.46, 0.86, 0.10)
m = (fist | thumb | cuff).astype(float).reshape(T, TS, T, TS).mean((1, 3))
a8 = np.clip(np.round(m * 255), 0, 255).astype(np.uint8).tobytes()
with open(out, "a") as f:
    f.write('\nstatic const uint8_t icon_thumb_px[] = {\n')
    for i in range(0, len(a8), 24):
        f.write('  ' + ','.join(str(x) for x in a8[i:i + 24]) + ',\n')
    f.write('};\n')
    f.write(f'const lv_image_dsc_t icon_thumb_36 = {{ .header = {{ .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, '
            f'.w = {T}, .h = {T}, .stride = {T} }}, .data_size = {len(a8)}, .data = icon_thumb_px }};\n')
# a preview for the eye (not in git): python tools/make_music_icon.py /some/preview.bmp
import struct, sys
if len(sys.argv) > 1:
    rows = np.clip(icon * COVER[..., None], 0, 255).astype(np.uint8)[::-1, :, ::-1]
    pad = (4 - S * 3 % 4) % 4
    data = b''.join(rows[r].tobytes() + b'\0' * pad for r in range(S))
    Path(sys.argv[1]).write_bytes(b'BM' + struct.pack('<IHHI', 54 + len(data), 0, 0, 54) +
                                  struct.pack('<IiiHHIIiiII', 40, S, S, 1, 24, 0, len(data), 2835, 2835, 0, 0) + data)
print("ok", out)
