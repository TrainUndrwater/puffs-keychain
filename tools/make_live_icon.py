#!/usr/bin/env python3
"""Draws tools/drawer-icons/live.png, the Live app's drawer icon: watchOS round like the others, pink to
red, five white sound bars. Then run tools/make_drawer_icons.py, which writes firmware/main/icon_live.c."""
import struct
import zlib
from pathlib import Path
import numpy as np

N, SS = 400, 3
v = (np.arange(N * SS) + 0.5) / (N * SS) * 2 - 1
X, Y = np.meshgrid(v, v)
R = np.hypot(X, Y)
t = ((Y + 1) / 2)[..., None]
img = np.array([255, 122, 158.]) * (1 - t) + np.array([226, 32, 84.]) * t
img += 60 * np.clip(1 - np.abs(R - 0.965) / 0.03, 0, 1)[..., None] * (0.35 + 0.65 * np.clip(-Y, 0, 1))[..., None]   # glass rim


def bars(dy=0.0):
    m = np.zeros_like(X, bool)
    for x, h in zip((-0.44, -0.22, 0, 0.22, 0.44), (0.12, 0.30, 0.46, 0.24, 0.10)):
        m |= np.hypot(X - x, np.maximum(np.abs(Y - dy) - h, 0)) <= 0.066
    return m[..., None]


img = np.where(bars(0.03), img * 0.86, img)
img = np.where(bars(), 255, img)
a = (R <= 0.985)[..., None] * 255.0
px = np.concatenate([np.clip(img, 0, 255) * (a > 0), a], 2).reshape(N, SS, N, SS, 4).mean((1, 3))
px[..., :3] = np.where(px[..., 3:] > 0, px[..., :3] * 255 / np.maximum(px[..., 3:], 1), 0)
raw = b"".join(b"\0" + r.tobytes() for r in np.clip(np.round(px), 0, 255).astype(np.uint8))


def chunk(k, d):
    return struct.pack(">I", len(d)) + k + d + struct.pack(">I", zlib.crc32(k + d))


out = Path(__file__).resolve().parent / "drawer-icons" / "live.png"
out.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", N, N, 8, 6, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))
