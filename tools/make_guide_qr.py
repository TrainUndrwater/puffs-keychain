#!/usr/bin/env python3
"""The Guide app's QR code (owner, 19 Dec 1:19 PM: "a QR code people can scan to navigate to
guide.html"; mockup project files firmware/mockups/guide-qr/, OK'd 1:52 PM).

Made once, here, never on the keychain: the code for GUIDE_URL, error correction M (version 4,
33 x 33 modules), each module 7 x 7 px, black on white, written as one 231 x 231 L8 (8-bit grey)
image into firmware/main/guide_qr.c. The keychain draws it 1:1 inside a white card that is the
quiet zone. No QR library on the keychain, no work at run time.

Run: python3 tools/make_guide_qr.py   (needs `pip install qrcode`, only to regenerate)"""
import sys
from pathlib import Path

GUIDE_URL = "https://trainundrwater.github.io/puffs-keychain/guide.html"
MODULE = 7
OUT = Path(__file__).resolve().parents[1] / "firmware" / "main" / "guide_qr.c"


def matrix(url=GUIDE_URL):
    import qrcode
    q = qrcode.QRCode(error_correction=qrcode.constants.ERROR_CORRECT_M, border=0)
    q.add_data(url)
    q.make(fit=True)
    return q.get_matrix()


def main():
    m = matrix()
    n = len(m)
    side = n * MODULE
    px = bytearray()
    for row in m:
        line = bytearray()
        for dark in row: line += bytes([0 if dark else 255]) * MODULE
        px += line * MODULE
    assert len(px) == side * side
    rows = ["  " + ",".join(str(b) for b in px[i:i + 40]) + "," for i in range(0, len(px), 40)]
    bits = "\n".join(" * " + "".join("#" if d else "." for d in r) for r in m)
    OUT.write_text(f"""// The Guide app's QR code: {GUIDE_URL}
// Written by tools/make_guide_qr.py (do not edit). {n} x {n} modules, {MODULE} px each, L8, drawn 1:1.
/*
{bits}
 */
#include "lvgl.h"

const char guide_qr_url[] = "{GUIDE_URL}";
static const uint8_t guide_qr_px[] = {{
""" + "\n".join(rows) + f"""
}};
const lv_image_dsc_t guide_qr = {{ .header = {{ .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_L8, .w = {side}, .h = {side}, .stride = {side} }}, .data_size = {side * side}, .data = guide_qr_px }};
""")
    print("ok", OUT, f"{side} x {side}")


if __name__ == "__main__":
    sys.exit(main())
