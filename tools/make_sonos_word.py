#!/usr/bin/env python3
"""firmware/main/sonos_word.c: Sonos' wordmark for the thin music card in Messages, cut from the drawer's own Sonos icon
(tools/drawer-icons/music.png) and made 66 px wide, coverage only (A8), so the card colours it.
Run: companion/.venv-faces/bin/python tools/make_sonos_word.py"""
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
W = 66
im = np.asarray(Image.open(ROOT / "tools/drawer-icons/music.png").convert("RGB"), float).mean(2)
m = np.clip((im - 70) / 170, 0, 1)                    # white letters on a near-black disc
m[:150], m[250:], m[:, :40], m[:, 360:] = 0, 0, 0, 0  # (the disc's rim)
ys, xs = np.where(m > 0.3)
m = m[ys.min() - 1:ys.max() + 2, xs.min() - 1:xs.max() + 2]
H = round(W * m.shape[0] / m.shape[1])
px = np.asarray(Image.fromarray((m * 255).astype("uint8")).resize((W, H), Image.LANCZOS))
rows = "".join("  " + ",".join(str(v) for v in r) + ",\n" for r in px)
(ROOT / "firmware/main/sonos_word.c").write_text(
    "// sonos_word.c: made by tools/make_sonos_word.py from tools/drawer-icons/music.png\n#include \"lvgl.h\"\n\n"
    f"static const uint8_t PX[] = {{\n{rows}}};\nconst lv_image_dsc_t sonos_word = {{ .header = {{ .magic = LV_IMAGE_HEADER_MAGIC, "
    f".cf = LV_COLOR_FORMAT_A8, .w = {W}, .h = {H}, .stride = {W} }}, .data_size = sizeof(PX), .data = PX }};\n")
print(W, H)
