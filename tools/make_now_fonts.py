#!/usr/bin/env python3
"""Now's fonts (29 Dec): Inter SemiBold 29 and Medium 22 for a row's two lines, Oswald at weight 600,
74 and 58 px, digits and colon, for an event's time. 4 bpp, written as LVGL fonts in lv_font_conv's layout.
Sources, both SIL OFL 1.1: Inter 4.1 (extras/ttf), firmware/fonts/Oswald-wght.ttf. Needs a Python with Pillow:
    python -I tools/make_now_fonts.py <folder with Inter-SemiBold.ttf and Inter-Medium.ttf>
"""
import sys
from pathlib import Path
from PIL import ImageFont

ROOT = Path(__file__).resolve().parents[1]
TEXT = [chr(c) for c in range(0x20, 0x7F)] + [chr(c) for c in (0xB0, 0xB7, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026)]
LATIN = [chr(c) for c in range(0x20, 0x7F)] + [chr(c) for c in range(0xA0, 0x100)] + [chr(c) for c in (0x2013, 0x2018, 0x2019, 0x201C, 0x201D, 0x2026)]
TIME = list("0123456789:")


def cmaps(chars):
    runs, out = [], []
    for i, ch in enumerate(chars):
        c = ord(ch)
        if runs and c == runs[-1][0] + runs[-1][1]:
            runs[-1][1] += 1
        else:
            runs.append([c, 1, i + 1])
    for a, n, g in runs:
        out.append(f"    {{.range_start = {a}, .range_length = {n}, .glyph_id_start = {g}, .unicode_list = NULL, .glyph_id_ofs_list = NULL,\n"
                   "     .list_length = 0, .type = LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY},")
    return "\n".join(out), len(runs)


def make(name, ttf, size, chars, wght=None):
    f = ImageFont.truetype(str(ttf), size, layout_engine=ImageFont.Layout.BASIC)
    if wght:
        f.set_variation_by_axes([wght])
    asc, desc = f.getmetrics()
    big = ImageFont.truetype(str(ttf), size * 16, layout_engine=ImageFont.Layout.BASIC)   # advances in 1/16 px
    if wght:
        big.set_variation_by_axes([wght])
    data, dsc, top, low = bytearray(), [], 0, 0
    for ch in chars:
        mask, (ox, oy) = f.getmask2(ch, mode="L")
        w, h = mask.size
        px = bytes(mask)
        rows = [y for y in range(h) if any(px[y * w:(y + 1) * w])]
        cols = [x for x in range(w) if any(px[y * w + x] for y in range(h))]
        adv = round(big.getlength(ch))
        if not rows:
            dsc.append((len(data), adv, 0, 0, 0, 0))
            continue
        y0, y1, x0, x1 = rows[0], rows[-1], cols[0], cols[-1]
        nib = [round(px[y * w + x] / 17) for y in range(y0, y1 + 1) for x in range(x0, x1 + 1)]
        if len(nib) % 2:
            nib.append(0)
        up = asc - oy - y1 - 1                    # the box's bottom over the baseline
        dsc.append((len(data), adv, x1 - x0 + 1, y1 - y0 + 1, ox + x0, up))
        data += bytes(a << 4 | b for a, b in zip(nib[::2], nib[1::2]))
        top, low = max(top, up + y1 - y0 + 1), min(low, up)
    if chars is TIME:                             # digits stand on the line: no room under it
        asc, desc = top, -low
    cm, n = cmaps(chars)
    hexs = "\n".join("    " + ", ".join(f"0x{b:02x}" for b in data[i:i + 24]) + "," for i in range(0, len(data), 24))
    rows = "\n".join(f"    {{.bitmap_index = {i}, .adv_w = {a}, .box_w = {w}, .box_h = {h}, .ofs_x = {x}, .ofs_y = {y}}}," for i, a, w, h, x, y in dsc)
    (ROOT / "firmware" / "main" / f"{name}.c").write_text(f"""// Made by tools/make_now_fonts.py: {Path(ttf).name}{f" at wght {wght}" if wght else ""}, {size} px, 4 bpp (SIL OFL 1.1)
#include "lvgl.h"
static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {{
{hexs}
}};
static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {{
    {{.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0}},
{rows}
}};
static const lv_font_fmt_txt_cmap_t cmaps[] = {{
{cm}
}};
static const lv_font_fmt_txt_dsc_t font_dsc = {{
    .glyph_bitmap = glyph_bitmap, .glyph_dsc = glyph_dsc, .cmaps = cmaps, .kern_dsc = NULL, .kern_scale = 0,
    .cmap_num = {n}, .bpp = 4, .kern_classes = 0, .bitmap_format = 0,
}};
const lv_font_t {name} = {{
    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt, .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,
    .line_height = {asc + desc}, .base_line = {desc}, .subpx = LV_FONT_SUBPX_NONE,
    .underline_position = -2, .underline_thickness = 1, .dsc = &font_dsc, .fallback = NULL, .user_data = NULL,
}};
""")
    print(f"{name}: {len(data)} bytes, line {asc + desc}, base {desc}")


if __name__ == "__main__":
    inter = Path(sys.argv[1])
    make("inter_semibold_29", inter / "Inter-SemiBold.ttf", 29, TEXT)
    make("inter_medium_22", inter / "Inter-Medium.ttf", 22, TEXT)
    make("inter_semibold_21", inter / "Inter-SemiBold.ttf", 21, LATIN)      # the speakers' tiles (30 Dec)
    make("inter_bold_26", inter / "Inter-Bold.ttf", 26, TEXT)              # the calendar card (30 Dec)
    make("inter_regular_19", inter / "Inter-Regular.ttf", 19, TEXT)
    make("oswald_74_time", ROOT / "firmware/fonts/Oswald-wght.ttf", 74, TIME, 600)
    make("oswald_54_time", ROOT / "firmware/fonts/Oswald-wght.ttf", 54, TIME, 600)   # ... with four cells on it
    make("oswald_38_time", ROOT / "firmware/fonts/Oswald-wght.ttf", 38, TIME, 600)   # ... beside a fresh alert
    make("oswald_58_time", ROOT / "firmware/fonts/Oswald-wght.ttf", 58, TIME, 600)
