#!/usr/bin/env python3
"""firmware/main/inter_semibold_{62,85}_clock.c: the recording clock's font, Inter SemiBold, digits and colon: 62 px on
the recording screen, 85 px on the dark screen of a long meeting,
every digit the same width so the running time doesn't shake (lv_font_conv can't turn on Inter's tabular digits).
Source: @fontsource/inter 5.2.5, files/inter-latin-600-normal.woff (SIL OFL 1.1). First, for each size:
    npx lv_font_conv@1.5.3 --font inter-latin-600-normal.woff --symbols "0123456789:" --size 62 --bpp 4 --format lvgl \\
        --lv-include lvgl.h --no-compress -o firmware/main/inter_semibold_62_clock.c
then: python3 tools/make_note_clock.py"""
import re
from pathlib import Path

MAIN = Path(__file__).resolve().parents[1] / "firmware" / "main"
G = re.compile(r"(\{\.bitmap_index = \d+, \.adv_w = )(\d+)(, \.box_w = )(\d+)(, \.box_h = )(\d+)(, \.ofs_x = )(-?\d+)")


def main(size):
    out = MAIN / f"inter_semibold_{size}_clock.c"
    s = out.read_text()
    adv = [int(m.group(2)) for m in G.finditer(s)][1:11]   # after the reserved one: 0..9 (then the colon)
    want, n = max(adv), -1

    def even(m):
        nonlocal n
        n += 1
        if not 1 <= n <= 10:
            return m.group(0)
        w = int(m.group(4))
        return f"{m[1]}{want}{m[3]}{w}{m[5]}{m[6]}{m[7]}{round((want / 16 - w) / 2)}"
    out.write_text(G.sub(even, s))
    print(size, "px: digits", want / 16, "px wide")


if __name__ == "__main__":
    main(62)
    main(85)
