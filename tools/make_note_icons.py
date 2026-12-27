#!/usr/bin/env python3
"""Voice notes' glyphs: Material Symbols Rounded as A8 masks at the size each is drawn, rasterized here once by
make_vc_icons.py's code and written to firmware/main/note_icons.c. Sources and hashes: tools/material-symbols/SOURCE.md.

Run: python3 tools/make_note_icons.py          (stdlib only)
     python3 tools/make_note_icons.py --check  (fails if note_icons.c is out of date)"""
import hashlib
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from make_vc_icons import ROOT, SRC, flatten, raster  # noqa: E402

OUT = ROOT / "firmware" / "main" / "note_icons.c"
PINNED = {
    "play_arrow.svg": "030e9c1d75421ff0ee11a3ff933808734b46753ae8c71fccf43fcc1703e53cf7",
    "pause.svg": "c7e3775b44fd2a1680aa8e9a7135824592ebdc7c0f9194fa230aa513a27004bd",
    "replay.svg": "8fa765c1381f3cbee473db90338affeae84d5ee0a75cc4fad9a681d613184b60",
    "check.svg": "2f7c9eb41873c85f3fce5233ed88e2cefc7b54d97b22653aeef6f711c3a0f9c8",
}
# C name, source, box px, the 24-unit em in px, mirrored, what it is
ICONS = [
    ("note_icon_play", "play_arrow.svg", 40, 56, False, "play"),
    ("note_icon_pause", "pause.svg", 40, 48, False, "pause"),
    ("note_icon_back", "replay.svg", 44, 54, False, "back 15 s (the 15 is a label)"),
    ("note_icon_fwd", "replay.svg", 44, 54, True, "on 15 s"),
    ("note_icon_check", "check.svg", 84, 104, False, "Saved"),
]


def build():
    for name, want in PINNED.items():
        got = hashlib.sha256((SRC / name).read_bytes()).hexdigest()
        if got != want:
            sys.exit(f"{name}: sha256 {got}, pinned {want} (see SOURCE.md)")
    out = ["// note_icons.c: made by tools/make_note_icons.py from Material Symbols Rounded (Apache-2.0,",
           "// tools/material-symbols/SOURCE.md). Do not edit: run the script. A8 masks drawn 1:1, recoloured.",
           '#include "note_icons.h"', ""]
    for cname, src, size, em, mirror, what in ICONS:
        svg = (SRC / src).read_text()
        vb = [float(v) for v in re.search(r'viewBox="([^"]+)"', svg).group(1).split()]
        px = raster(flatten(re.search(r' d="([^"]+)"', svg).group(1)), size, em, vb)
        rows = [px[r * size:(r + 1) * size] for r in range(size)]
        if mirror:
            rows = [r[::-1] for r in rows]
        out += [f"// {what}: {src}, {size} x {size}", f"static const uint8_t {cname}_px[{size * size}] = {{"]
        out += ["    " + ",".join(str(v) for v in r) + "," for r in rows]
        out += ["};", f"const lv_image_dsc_t {cname} = {{",
                f"    .header = {{ .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = {size}, .h = {size}, .stride = {size} }},",
                f"    .data_size = {size * size},", f"    .data = {cname}_px,", "};", ""]
    return "\n".join(out)


if __name__ == "__main__":
    text = build()
    if "--check" in sys.argv:
        sys.exit(0 if OUT.read_text() == text else "note_icons.c is out of date: run tools/make_note_icons.py")
    OUT.write_text(text)
    print("wrote", OUT)
