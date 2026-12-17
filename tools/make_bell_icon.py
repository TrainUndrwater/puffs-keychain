#!/usr/bin/env python3
"""Silent's icon (16 Dec 6:17 PM): our own bell with a slash (SF Symbols bell.slash style), and the
frames of its one-shot ring, written as LVGL A8 images (alpha only: the colour comes from image
recolor) into firmware/main/icon_bell.c. The timing is firmware/main/bell_anim.h's, repeated here.
Run: /usr/bin/python3 tools/make_bell_icon.py [preview.png]"""
import math
import sys
from pathlib import Path
from PIL import Image, ImageDraw

SS = 8                  # supersampling
FRAME_MS, ON_FRAMES, OFF_FRAMES = 40, 12, 9
SWING_MS, SWING_DEG, DECAY_MS, PERIOD_MS, LAG = 320, 18.0, 110.0, 160.0, 0.22
SLASH_IN0, SLASH_IN1, SLASH_OUT1 = 300, 440, 140


def angle(t):
    if t < 0 or t >= SWING_MS:
        return 0.0
    return SWING_DEG * math.exp(-t / DECAY_MS) * math.sin(2 * math.pi * t / PERIOD_MS)


def slash(on, t):
    if on:
        return 0.0 if t <= SLASH_IN0 else 1.0 if t >= SLASH_IN1 else (t - SLASH_IN0) / (SLASH_IN1 - SLASH_IN0)
    return 1.0 if t <= 0 else 0.0 if t >= SLASH_OUT1 else 1 - t / SLASH_OUT1


# design grid: 24 units, the pivot at the top of the stem
PIVOT = (12.0, 2.6)


def rot(p, deg):
    a = math.radians(deg)
    x, y = p[0] - PIVOT[0], p[1] - PIVOT[1]
    return (PIVOT[0] + x * math.cos(a) - y * math.sin(a), PIVOT[1] + x * math.sin(a) + y * math.cos(a))


def bell_outline():
    """The bell's outline as a closed path: a dome on straight-ish sides that flare into a lip."""
    pts = []
    # right side, top to bottom: the dome (a half-ellipse), the side, the flare
    for i in range(0, 19):
        a = math.pi * i / 36            # 0 .. 90 degrees down the dome's right
        pts.append((12 + 6.2 * math.sin(a), 9.4 - 5.6 * math.cos(a)))
    for i in range(1, 11):
        s = i / 10
        pts.append((18.2 + 0.6 * s * s, 9.4 + 5.0 * s))          # the side, easing out
    for i in range(1, 9):
        s = i / 8
        pts.append((18.8 + 2.4 * s * s, 14.4 + 2.6 * math.sin(s * math.pi / 2)))   # the flare to the lip
    right = pts
    left = [(24 - x, y) for x, y in reversed(right)]
    return right + left                   # closed by the lip line between (21.2, 17) and (2.8, 17)


def glyph(n, deg=0.0, cdeg=0.0, sl=0.0, wipe=False, margin=0.0):
    S = n * SS
    u = S / (24.0 + 2 * margin)
    off = margin * u

    def P(p):
        return (off + p[0] * u, off + p[1] * u)

    im = Image.new("L", (S, S), 0)
    d = ImageDraw.Draw(im)
    w = max(int(2.66 * u), SS)   # 1.4x the first bell (owner, 16 Dec 6:23 PM: bolder)                                # stroke
    body = [P(rot(p, deg)) for p in bell_outline()]
    d.line(body + [body[0]], fill=255, width=w, joint="curve")
    lip = (rot((2.4, 17.0), deg), rot((21.6, 17.0), deg))   # the lip, a touch wider than the flare
    d.line([P(lip[0]), P(lip[1])], fill=255, width=w)
    for q in lip:
        x, y = P(q)
        d.ellipse([x - w / 2, y - w / 2, x + w / 2, y + w / 2], fill=255)
    sx, sy = P(rot((12, 2.6), deg))                          # the stem: a small knob on top
    d.ellipse([sx - 1.6 * u, sy - 1.6 * u, sx + 1.6 * u, sy + 1.6 * u], fill=255)
    cx, cy = P(rot((12, 20.4), cdeg))                        # the clapper, swinging a little behind
    d.ellipse([cx - 2.4 * u, cy - 2.4 * u, cx + 2.4 * u, cy + 2.4 * u], fill=255)
    if sl > 0:                                               # the slash, with a background gap each side
        a, b = (3.0, 1.6), (21.0, 22.4)
        if wipe:   # wiping away: the part left runs from a point moving down to the end
            p0 = (b[0] - (b[0] - a[0]) * sl, b[1] - (b[1] - a[1]) * sl)
            p1 = b
        else:      # drawing in: from the start to a point moving down
            p0, p1 = a, (a[0] + (b[0] - a[0]) * sl, a[1] + (b[1] - a[1]) * sl)
        gap = w + int(3.4 * u)
        d.line([P(p0), P(p1)], fill=0, width=gap)
        for q in (p0, p1):
            x, y = P(q)
            d.ellipse([x - gap / 2, y - gap / 2, x + gap / 2, y + gap / 2], fill=0)
        d.line([P(p0), P(p1)], fill=255, width=w)
        for q in (p0, p1):
            x, y = P(q)
            d.ellipse([x - w / 2, y - w / 2, x + w / 2, y + w / 2], fill=255)
    return im.resize((n, n), Image.LANCZOS)


MARGIN = 2.8   # design units around the bell: room for the swing inside the 40 px frame


def frames(on):
    out = []
    for i in range(ON_FRAMES if on else OFF_FRAMES):
        t = i * FRAME_MS
        out.append(glyph(40, angle(t), (1 - LAG) * angle(t), slash(on, t), wipe=not on, margin=MARGIN))
    return out


def c_image(name, im):
    data = im.tobytes()
    n = im.width
    rows = ",\n".join("    " + ", ".join(f"0x{b:02x}" for b in data[i:i + 20]) for i in range(0, len(data), 20))
    return (f"static const uint8_t {name}_map[] = {{\n{rows}\n}};\n"
            f"const lv_image_dsc_t {name} = {{\n"
            f"    .header = {{ .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = {n}, .h = {n}, .stride = {n} }},\n"
            f"    .data_size = sizeof({name}_map), .data = {name}_map,\n}};\n\n")


src = ["// Generated by tools/make_bell_icon.py: our own bell and bell-with-slash (A8), and the frames\n"
       "// of Silent's one-shot ring (timing: bell_anim.h).\n#include \"lvgl.h\"\n\n"]
src.append(c_image("icon_bell_40", glyph(40, margin=MARGIN)))
src.append(c_image("icon_bell_slash_40", glyph(40, sl=1.0, margin=MARGIN)))
src.append(c_image("icon_bell_slash_20", glyph(20, sl=1.0, margin=0.6)))
on, off = frames(True), frames(False)
for i, im in enumerate(on):
    src.append(c_image(f"bell_on_{i}", im))
for i, im in enumerate(off):
    src.append(c_image(f"bell_off_{i}", im))
src.append("const lv_image_dsc_t *const icon_bell_on[%d] = { %s };\n" % (len(on), ", ".join(f"&bell_on_{i}" for i in range(len(on)))))
src.append("const lv_image_dsc_t *const icon_bell_off[%d] = { %s };\n" % (len(off), ", ".join(f"&bell_off_{i}" for i in range(len(off)))))
src.append("// angles (deg) per frame, for the host test: " + " ".join(f"{angle(i * FRAME_MS):.2f}" for i in range(ON_FRAMES)) + "\n")
out = Path(__file__).resolve().parents[1] / "firmware/main/icon_bell.c"
out.write_text("".join(src))
print("wrote", out)

if len(sys.argv) > 1:   # a contact sheet to look at: the statics, then the on and off frames, 3x
    sheet = Image.new("L", (40 * 12 * 3, 40 * 3 * 3), 30)
    row = [glyph(40, margin=MARGIN), glyph(40, sl=1.0, margin=MARGIN), glyph(20, sl=1.0, margin=0.6)]
    for r, ims in enumerate([row, on, off]):
        for c, im in enumerate(ims):
            sheet.paste(im.resize((im.width * 3, im.height * 3), Image.NEAREST), (c * 120, r * 120))
    sheet.save(sys.argv[1])
