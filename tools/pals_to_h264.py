#!/usr/bin/env python3
"""
Turn a pal's sprite files (.bin, as made by sprites_to_sd.py) into H.264 clips
the keychain can stream (firmware option CONFIG_PUFFS_VIDEO_PALS).

    python3 tools/pals_to_h264.py ~/Puffs/sd-staging-v5/puffs/sprites/tansy ~/Puffs/h264/tansy --size 288

Writes v<size>-<state>.bin per state (an H.264 stream, named .bin so the
keychain's Wi-Fi upload takes it). Needs ffmpeg with libx264 and numpy.
The clips are constrained baseline (what the keychain's software decoder
handles): one reference frame, no B-frames, a key frame at the start of
every loop, an access unit delimiter before each picture and the stream
headers repeated, square and a multiple of 16 px. The keychain scales the
picture up to fill the screen.
"""
import argparse
import struct
import subprocess
from pathlib import Path

import numpy as np


def frames(data):
    if data[:4] != b"PSPR":
        raise ValueError("not a sprite file")
    ver, fmt, w, h, n, loop = struct.unpack_from("<BBHHHH", data, 4)
    if fmt != 0:
        raise ValueError("only RGB565 sprites")
    o = 14
    for _ in range(n):
        img = np.zeros((h, w), dtype=np.uint16)
        if ver == 2:
            ln, = struct.unpack_from("<I", data, o)
            o += 4
            for y in range(h):
                x0, c = struct.unpack_from("<HH", data, o)
                o += 4
                if c:
                    img[y, x0:x0 + c] = np.frombuffer(data, "<u2", c, o)
                    o += 2 * c
        else:
            img[:] = np.frombuffer(data, "<u2", w * h, o).reshape(h, w)
            o += w * h * 2
        yield img


def rgb(v):
    r = ((v >> 11) & 31) * 255 // 31
    g = ((v >> 5) & 63) * 255 // 63
    b = (v & 31) * 255 // 31
    return np.stack([r, g, b], -1).astype(np.uint8)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("src", type=Path, help="pal folder holding <state>.bin")
    ap.add_argument("dst", type=Path)
    ap.add_argument("--size", type=int, default=288, help="clip size in px (a multiple of 16)")
    ap.add_argument("--crf", type=int, default=20)
    a = ap.parse_args()
    if a.size % 16:
        ap.error("--size must be a multiple of 16")
    a.dst.mkdir(parents=True, exist_ok=True)
    for f in sorted(a.src.glob("*.bin")):
        if f.stem == "sleep8" or f.stem.startswith("v"):
            continue   # the 8-color doze loop stays frames
        data = f.read_bytes()
        ver, fmt, w, h, n, loop = struct.unpack_from("<BBHHHH", data, 4)
        out = a.dst / f"v{a.size}-{f.stem}.bin"
        cmd = ["ffmpeg", "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{w}x{h}",
               "-r", f"{n * 1000 / loop:.3f}", "-i", "-", "-vf", f"scale={a.size}:{a.size}:flags=lanczos",
               "-c:v", "libx264", "-profile:v", "baseline", "-level", "3.0", "-pix_fmt", "yuv420p",
               "-refs", "1", "-bf", "0", "-g", str(n), "-keyint_min", str(n), "-sc_threshold", "0",
               "-crf", str(a.crf), "-x264-params", "aud=1:repeat-headers=1", "-f", "h264", str(out)]
        p = subprocess.Popen(cmd, stdin=subprocess.PIPE)
        for img in frames(data):
            p.stdin.write(rgb(img).tobytes())
        p.stdin.close()
        if p.wait():
            raise SystemExit(f"ffmpeg failed on {f.name}")
        print(f"{f.stem}: {n} frames, {out.stat().st_size // 1024} KB")


if __name__ == "__main__":
    main()
