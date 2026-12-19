#!/usr/bin/env python3
"""The Cameras app's drawer icon (mockup cameras-app.png, 17 Dec): teal squircle, white camera.
Was: the Haptics lab app's drawer icon (16 Dec 5:58 PM mockup): the same squircle as tools/make_icons.py,
purple (#B07CFF to #6B3FE0) with a white zig-zag waveform, plus the 36 px thumb for its rating buttons.
Written to firmware/main/icon_cameras.c. Run: companion/.venv-voice/bin/python tools/make_haptics_icon.py"""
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


# a video camera: a rounded body and a lens wedge on the right, white on teal
img = base('#4FD1E8', '#0A84C9')
def rbox(x0, y0, x1, y1, r):
    qx = np.maximum(np.maximum(x0 + r - X, X - (x1 - r)), 0)
    qy = np.maximum(np.maximum(y0 + r - Y, Y - (y1 - r)), 0)
    return np.hypot(qx, qy) <= r
cam = rbox(-0.58, -0.32, 0.20, 0.32, 0.12)
wedge = (X >= 0.24) & (X <= 0.60) & (np.abs(Y) <= 0.10 + (X - 0.24) * 0.55)
icon = put(img, cam | wedge, hexc('#FFFFFF'))

COVER = inside.reshape(S, SS, S, SS).mean((1, 3))
acc = (icon * inside[..., None]).reshape(S, SS, S, SS, 3).sum((1, 3))
n = inside.reshape(S, SS, S, SS).sum((1, 3))[..., None]
icon = np.where(n > 0, acc / np.maximum(n, 1), 0)
im = np.clip(np.round(icon), 0, 255).astype(np.uint16)
px = (((im[..., 0] >> 3) << 11) | ((im[..., 1] >> 2) << 5) | (im[..., 2] >> 3)).astype('<u2').tobytes()
b = px + np.clip(np.round(COVER * 255), 0, 255).astype(np.uint8).tobytes()
out = Path(__file__).resolve().parents[1] / "firmware/main/icon_cameras.c"
with open(out, "w") as f:
    f.write('// The Cameras app\'s drawer icon, rendered by tools/make_cameras_icon.py\n'
            '// (same squircle as tools/make_icons.py). RGB565 + 8-bit alpha.\n#include "lvgl.h"\n\n'
            'static const uint8_t icon_cameras_px[] = {\n')
    for i in range(0, len(b), 24):
        f.write('  ' + ','.join(str(x) for x in b[i:i + 24]) + ',\n')
    f.write('};\n')
    f.write(f'const lv_image_dsc_t icon_cameras = {{ .header = {{ .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565A8, '
            f'.w = {S}, .h = {S}, .stride = {S * 2} }}, .data_size = {len(b)}, .data = icon_cameras_px }};\n')

import struct, sys
if len(sys.argv) > 1:
    rows = np.clip(icon * COVER[..., None], 0, 255).astype(np.uint8)[::-1, :, ::-1]
    pad = (4 - S * 3 % 4) % 4
    data = b''.join(rows[r].tobytes() + b'\0' * pad for r in range(S))
    Path(sys.argv[1]).write_bytes(b'BM' + struct.pack('<IHHI', 54 + len(data), 0, 0, 54) +
                                  struct.pack('<IiiHHIIiiII', 40, S, S, 1, 24, 0, len(data), 2835, 2835, 0, 0) + data)
print("ok", out)
