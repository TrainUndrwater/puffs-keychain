#!/usr/bin/env python3
"""The Guide app's QR code (owner, 19 Dec 1:19 PM: "a QR code people can scan to navigate to
guide.html"; mockup project files firmware/mockups/guide-qr/, OK'd 1:52 PM).

Made once, here, never on the keychain: the code for GUIDE_URL, error correction M (version 4,
33 x 33 modules), each module 7 x 7 px, black on white, written as one 231 x 231 L8 (8-bit grey)
image. The keychain draws it 1:1 inside a white card that is the quiet zone. No QR library on the keychain.
Since the lean program (27 Dec) guide_qr.c holds only the modules, one bit each (33 x 5 bytes, not the 53 KB
picture, which took PSRAM all the time): guide_qr_image() in nav.c paints the same 231 x 231 picture into
PSRAM on the Guide's first open.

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


def write(m):
    n = len(m)
    rb = (n + 7) // 8
    bits = []
    for row in m:
        v = bytearray(rb)
        for x, dark in enumerate(row):
            if dark:
                v[x // 8] |= 0x80 >> (x % 8)
        bits.append("  " + ",".join(f"0x{b:02x}" for b in v) + ",")
    art = "\n".join(" * " + "".join("#" if d else "." for d in r) for r in m)
    OUT.write_text(f"""// The Guide app's QR code: {GUIDE_URL}
// Written by tools/make_guide_qr.py (do not edit). {n} x {n} modules, one bit each (first module = top bit),
// dark = 1; nav.c's guide_qr_image() paints them {MODULE} px each as a {n * MODULE} x {n * MODULE} L8 picture.
/*
{art}
 */
#include <stdint.h>

const char guide_qr_url[] = "{GUIDE_URL}";
const int guide_qr_n = {n}, guide_qr_module = {MODULE};
const uint8_t guide_qr_bits[{n * rb}] = {{
""" + "\n".join(bits) + """
};
""")


def main():
    m = matrix()
    write(m)
    print("ok", OUT, f"{len(m)} x {len(m)} modules")


if __name__ == "__main__":
    sys.exit(main())
