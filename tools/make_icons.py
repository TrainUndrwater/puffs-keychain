import sys, struct, numpy as np
out_c, bmp, prev = sys.argv[1], sys.argv[2], sys.argv[3]
S, SS = 100, 4            # icon size, supersampling
N = S * SS
def grid():
    v = (np.arange(N) + 0.5) / N * 2 - 1
    return np.meshgrid(v, v)
X, Y = grid()
def hexc(h): return np.array([int(h[i:i+2], 16) for i in (1, 3, 5)], float)
RR = 0.44                                      # corner radius 22 px at 100 px
qx, qy = np.maximum(np.abs(X) - (1 - RR), 0), np.maximum(np.abs(Y) - (1 - RR), 0)
EDGE = np.maximum(np.maximum(np.abs(X), np.abs(Y)) - 1, np.hypot(qx, qy) - RR) * (np.hypot(qx, qy) > 0) + \
       (np.maximum(np.abs(X), np.abs(Y)) - 1) * (np.hypot(qx, qy) == 0)   # signed distance to the edge (<0 inside)
inside = (EDGE <= 0).astype(float)
def blur(m, r):
    k = 2 * r + 1
    p = np.pad(m, r, mode='edge'); c = p.cumsum(0); c = np.vstack([np.zeros((1, c.shape[1])), c]); m2 = (c[k:] - c[:-k]) / k
    p = m2; c = p.cumsum(1); c = np.hstack([np.zeros((c.shape[0], 1)), c]); return (c[:, k:] - c[:, :-k]) / k
def base(top, bot):
    t = ((Y + 1) / 2)[..., None]
    img = hexc(top) * (1 - t) + hexc(bot) * t
    # thin lighter highlight along the top edge
    d = -EDGE * S / 2                                   # px inside the edge
    hi = ((d < 1.5) & (Y < -0.3)).astype(float) * np.clip((-Y - 0.3) / 0.3, 0, 1) * 0.45   # 1.5 px white highlight on top
    lo = ((d < 1.2) & (Y > 0.3)).astype(float) * np.clip((Y - 0.3) / 0.3, 0, 1) * 0.25     # faint dark line at the bottom
    img = img * (1 - hi[..., None]) + 255 * hi[..., None]
    img = img * (1 - lo[..., None])
    return img
def put(img, mask, col, shadow=True):
    m = mask.astype(float)
    if shadow:   # faint drop shadow under the white glyph
        sh = blur(np.roll(m, int(0.035 * N), axis=0), int(0.03 * N)) * 0.22
        img = img * (1 - sh[..., None])
    return img * (1 - m[..., None]) + np.asarray(col, float) * m[..., None]
COVER = inside.reshape(S, SS, S, SS).mean((1, 3))       # edge coverage: the icon's alpha
def finish(img):
    # colour averaged over the covered samples only, so the edge keeps its own
    # colour (no black halo on a light page); the edge softness is the alpha
    acc = (img * inside[..., None]).reshape(S, SS, S, SS, 3).sum((1, 3))
    n = inside.reshape(S, SS, S, SS).sum((1, 3))[..., None]
    return np.where(n > 0, acc / np.maximum(n, 1), 0)
icons = {}
# Chat: orange, cream speech bubble with a tail at the bottom left
img = base('#FFB547', '#F2831D')
bub = ((X / 0.58) ** 2 + ((Y + 0.08) / 0.44) ** 2 <= 1)
def tri(p, a, b, c):
    (x, y) = p
    def s(p1, p2): return (x - p2[0]) * (p1[1] - p2[1]) - (p1[0] - p2[0]) * (y - p2[1])
    d1, d2, d3 = s(a, b), s(b, c), s(c, a)
    return ~(((d1 < 0) | (d2 < 0) | (d3 < 0)) & ((d1 > 0) | (d2 > 0) | (d3 > 0)))
tail = tri((X, Y), (-0.42, 0.10), (-0.56, 0.56), (-0.08, 0.30))
icons['chat'] = finish(put(img, bub | tail, hexc('#FFFBF2')))
# Settings: grey, light cog with three spokes and a hub
img = base('#A9ADB3', '#6F747B')
R = np.hypot(X, Y); A = np.arctan2(Y, X)
teeth = (np.cos(A * 8) > 0.15)
gear = (R <= np.where(teeth, 0.64, 0.53)) & (R >= 0.40)
spokes = np.zeros_like(R, bool)
for ang in (np.pi / 2, np.pi / 2 + 2 * np.pi / 3, np.pi / 2 + 4 * np.pi / 3):
    ux, uy = np.cos(ang), np.sin(ang)
    along = X * ux + Y * uy; across = np.abs(-X * uy + Y * ux)
    spokes |= (along > 0) & (along < 0.42) & (across < 0.055)
hub = (R <= 0.17)
icons['settings'] = finish(put(img, gear | spokes | hub, hexc('#F1F2F4')))
# Watching: blue, white eye, blue iris, dark pupil, white glint
img = base('#4AA3FF', '#1764E8')
eye = (np.hypot(X, Y - 0.62) <= 0.96) & (np.hypot(X, Y + 0.62) <= 0.96)
img = put(img, eye, hexc('#FFFFFF'))
iris = np.hypot(X, Y) <= 0.30
img = put(img, iris, hexc('#2C7FF5'), False)
img = put(img, np.hypot(X, Y) <= 0.13, hexc('#0B1630'), False)
img = put(img, np.hypot(X - 0.09, Y + 0.09) <= 0.055, hexc('#FFFFFF'), False)
icons['watch'] = finish(img)
# Pals: Tansy's head (first idle frame) on cream
d = open(bmp, 'rb').read()
off, w, h, bpp = struct.unpack_from('<I', d, 10)[0], *struct.unpack_from('<iiH', d, 18)[:2], struct.unpack_from('<H', d, 28)[0]
row = (w * bpp // 8 + 3) & ~3
a = np.frombuffer(d, np.uint8, row * abs(h), off).reshape(abs(h), row)[:, :w * bpp // 8].reshape(abs(h), w, bpp // 8)[..., 2::-1][..., :3]
if h > 0: a = a[::-1]
crop = a[2:160, 16:174].astype(float)    # cell 0: head and shoulders, ears near the top
lum = crop.mean(2)
bg = np.zeros(lum.shape, bool); dark = lum < 28
from collections import deque
q = deque((y, x) for y in range(crop.shape[0]) for x in (0, crop.shape[1] - 1) if dark[y, x])
q += deque((y, x) for x in range(crop.shape[1]) for y in (0, crop.shape[0] - 1) if dark[y, x])
for p in q: bg[p] = True
while q:
    y, x = q.popleft()
    for yy, xx in ((y+1,x),(y-1,x),(y,x+1),(y,x-1)):
        if 0 <= yy < dark.shape[0] and 0 <= xx < dark.shape[1] and dark[yy, xx] and not bg[yy, xx]:
            bg[yy, xx] = True; q.append((yy, xx))
alpha = 1 - blur(bg.astype(float), 1)
# soften the fur edge into the cream using brightness too
alpha = np.where(bg, np.clip(lum / 60, 0, 1) * 0.0, alpha)
t = np.linspace(0, 1, crop.shape[0])[:, None, None]
cream = hexc('#FFF6EA') * (1 - t) + hexc('#F1D9BD') * t
comp = crop * alpha[..., None] + cream * (1 - alpha[..., None])
# resample to N x N (nearest on the supersampled grid, then mean-down = area filter)
ys = (np.arange(N) * comp.shape[0] / N).astype(int); xs = (np.arange(N) * comp.shape[1] / N).astype(int)
big = comp[ys][:, xs]
icons['pals'] = finish(big)
# C arrays, RGB565 (little-endian, as LVGL wants)
def rgb565(im):
    im = np.clip(np.round(im), 0, 255).astype(np.uint16)
    return (((im[..., 0] >> 3) << 11) | ((im[..., 1] >> 2) << 5) | (im[..., 2] >> 3)).astype('<u2')
with open(out_c, 'w') as f:
    f.write('// App drawer icons, rendered on the Mac by tools/make_icons.py (rounded\n// square, soft gradient, top highlight, glyph shadow). RGB565 + 8-bit alpha,\n// so the edges look right on black and on white.\n#include "lvgl.h"\n\n')
    alpha = np.clip(np.round(COVER * 255), 0, 255).astype(np.uint8).tobytes()
    for k, im in icons.items():
        b = rgb565(im).tobytes() + alpha
        f.write(f'static const uint8_t icon_{k}_px[] = {{\n')
        for i in range(0, len(b), 24): f.write('  ' + ','.join(str(x) for x in b[i:i+24]) + ',\n')
        f.write('};\n')
        f.write(f'const lv_image_dsc_t icon_{k} = {{ .header = {{ .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565A8, .w = {S}, .h = {S}, .stride = {S*2} }}, .data_size = {len(b)}, .data = icon_{k}_px }};\n\n')
# preview: the drawer on a 466 round screen (icons only; labels are drawn by the keychain)
P = np.full((466, 466, 3), 255.0)   # light-mode preview
for k, (cx, cy) in {'chat': (160, 154), 'pals': (306, 154), 'settings': (160, 305), 'watch': (306, 305)}.items():
    a = COVER[..., None]
    P[cy-50:cy+50, cx-50:cx+50] = icons[k] * a + P[cy-50:cy+50, cx-50:cx+50] * (1 - a)
yy, xx = np.mgrid[0:466, 0:466]
P[np.hypot(xx - 233, yy - 233) > 233] = 40
cx, cy = 306 + 50, 305 - 50   # red badge
P[np.hypot(xx - cx, yy - cy) <= 15] = hexc('#FF3B30')
im = np.clip(P, 0, 255).astype(np.uint8)[::-1, :, ::-1]
rowb = 466 * 3; pad = (4 - rowb % 4) % 4
data = b''.join(im[r].tobytes() + b'\0' * pad for r in range(466))
open(prev, 'wb').write(b'BM' + struct.pack('<IHHI', 54 + len(data), 0, 0, 54) + struct.pack('<IiiHHIIiiII', 40, 466, 466, 1, 24, 0, len(data), 2835, 2835, 0, 0) + data)
print('ok', {k: v.shape for k, v in icons.items()})
