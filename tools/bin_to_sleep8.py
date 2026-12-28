"""Make a pal's 8-color sleep loop (sleep8.bin) from its sleep.bin: 12 frames, Bayer-dithered.
Usage: python3 tools/bin_to_sleep8.py sleep.bin sleep8.bin preview.png"""
import struct, sys, array
from PIL import Image
src, dst, prev = sys.argv[1:4]
d = open(src, 'rb').read()
ver, fmt, w, h, n, loop = struct.unpack('<BBHHHH', d[4:14]); p = 14
if ver != 2 or fmt != 0:   # 27 Dec: indexed version 3 faces aren't read here (convert their PNGs)
    sys.exit(f'{src}: version {ver} format {fmt}: only version 2 RGB565 rows')
want = set(range(0, n, 3))
frames = []
for i in range(n):
    ln, = struct.unpack('<I', d[p:p+4]); p += 4; body = d[p:p+ln]; p += ln
    if i not in want or len(frames) >= 12: continue
    rgb = bytearray(w * h * 3); q = 0
    for y in range(h):
        x0, cnt = struct.unpack('<HH', body[q:q+4]); q += 4
        vals = array.array('H', body[q:q+2*cnt]); q += 2*cnt
        o = (y * w + x0) * 3
        for v in vals:
            rgb[o] = (v >> 11) << 3; rgb[o+1] = ((v >> 5) & 63) << 2; rgb[o+2] = (v & 31) << 3; o += 3
    frames.append(Image.frombytes('RGB', (w, h), bytes(rgb)))
pal = Image.new('P', (1, 1))
cols = [(r, g, b) for r in (0, 255) for g in (0, 255) for b in (0, 255)]
pal.putpalette(sum(cols, ()) + (0, 0, 0) * 248)
B = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]   # 4x4 Bayer, like the other pals' sleep8
def bayer(im):
    px = bytearray(im.tobytes())
    for y in range(h):
        row = B[y & 3]
        for x in range(w):
            t = (row[x & 3] + 0.5) * 16
            o = (y * w + x) * 3
            for c in range(3):
                px[o + c] = 255 if px[o + c] > t else 0
    return Image.frombytes('RGB', (w, h), bytes(px))
LUT = [round(255 * (i / 255) ** 1.8) for i in range(256)]   # push darks down so the blue body doesn't flicker teal
out = [bayer(f.point(LUT * 3)) for f in frames]
with open(dst, 'wb') as f:
    f.write(b'PSPR' + struct.pack('<BBHHHH', 1, 0, w, h, len(out), loop))
    for im in out:
        px = im.tobytes(); a = array.array('H', bytes(len(px) // 3 * 2))
        for k in range(len(a)):
            r, g, b = px[3*k], px[3*k+1], px[3*k+2]
            a[k] = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
        f.write(a.tobytes())
sheet = Image.new('RGB', (w // 2 * 6, h // 2 * 2))
for i, im in enumerate(out): sheet.paste(im.resize((w // 2, h // 2), Image.NEAREST), ((i % 6) * w // 2, (i // 6) * h // 2))
sheet.save(prev)
print(len(out), 'frames', w, h)
