"""The UI v2 face clock's font: Oswald at weight 500 (Medium), 180 px, digits and colon, 4 bpp, written
into firmware/main/oswald_180_clock.c in place of lv_font_conv's glyphs (lv_font_conv can't pick a weight
of a variable font). Owner, 19 Dec 4:12 PM: the clock on the device was skinnier than the mockup, which
drew weight 500. Source: firmware/fonts/Oswald-wght.ttf (sha256 5b38c246e255a12f5712d640d56bcced0472466fc68983d2d0410ec0457c2817) (SIL OFL 1.1, OFL-Oswald.txt), rendered with
FreeType through Pillow at wght=500. Run with a Python that has Pillow:
    python -I tools/make_clock_font.py firmware/fonts/Oswald-wght.ttf firmware/main/oswald_180_clock.c
"""
import re
import sys
from PIL import ImageFont

WGHT, SIZE, CHARS = 500, 180, "0123456789:"


def main(ttf, out):
    f = ImageFont.truetype(ttf, SIZE)
    f.set_variation_by_axes([WGHT])
    asc = f.getmetrics()[0]
    glyphs, data = [], bytearray()
    for ch in CHARS:
        mask, (ox, oy) = f.getmask2(ch, mode="L")      # oy: top of the box below the line's top (ascent)
        w, h = mask.size
        px = bytes(mask)
        # trim empty rows/columns (lv_font_conv's boxes are tight)
        rows = [y for y in range(h) if any(px[y * w:(y + 1) * w])]
        cols = [x for x in range(w) if any(px[y * w + x] for y in range(h))]
        y0, y1, x0, x1 = rows[0], rows[-1], cols[0], cols[-1]
        bw, bh = x1 - x0 + 1, y1 - y0 + 1
        nib = [round(px[(y0 + y) * w + x0 + x] / 17) for y in range(bh) for x in range(bw)]
        if len(nib) % 2: nib.append(0)
        idx = len(data)
        data += bytes((nib[i] << 4) | nib[i + 1] for i in range(0, len(nib), 2))
        top = oy + y0                                   # box top, from the ascent line
        ofs_y = asc - (top + bh)                        # box bottom above the baseline
        glyphs.append(dict(idx=idx, adv=round(f.getlength(ch) * 16), w=bw, h=bh, ox=ox + x0, oy=ofs_y))
    base = max(0, -min(g["oy"] for g in glyphs))
    lh = max(g["oy"] + g["h"] for g in glyphs) + base
    src = open(out).read()
    lines, i = [], 0
    for k, ch in enumerate(CHARS):
        g = glyphs[k]
        n = (g["w"] * g["h"] + 1) // 2
        lines.append(f'    /* U+{ord(ch):04X} "{ch}" */')
        chunk = data[g["idx"]:g["idx"] + n]
        for j in range(0, len(chunk), 16):
            lines.append("    " + ", ".join(f"0x{b:x}" for b in chunk[j:j + 16]) + ",")
        lines.append("")
    bm = "static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {\n" + "\n".join(lines).rstrip() + "\n};"
    src = re.sub(r"static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap\[\] = \{.*?\n\};", lambda m: bm, src, flags=re.S)
    rows = ["    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0} /* id = 0 reserved */,"]
    rows += [f'    {{.bitmap_index = {g["idx"]}, .adv_w = {g["adv"]}, .box_w = {g["w"]}, .box_h = {g["h"]}, .ofs_x = {g["ox"]}, .ofs_y = {g["oy"]}}}'
             for g in glyphs]
    dsc = "static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {\n" + ",\n".join(rows) + "\n};"
    src = re.sub(r"static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc\[\] = \{.*?\n\};", lambda m: dsc, src, flags=re.S)
    src = re.sub(r"\.line_height = \d+,", f".line_height = {lh},", src)
    src = re.sub(r"\.base_line = \d+,", f".base_line = {base},", src)
    src = re.sub(r" \* Opts: .*", f" * Opts: tools/make_clock_font.py: Oswald-wght.ttf at wght {WGHT}, {SIZE} px, digits and colon, 4 bpp (was lv_font_conv, wght 400)", src)
    open(out, "w").write(src)
    print(f"wght {WGHT}: line {lh}, base {base}, {len(data)} bytes of glyphs")


if __name__ == "__main__":
    main(*sys.argv[1:3])
