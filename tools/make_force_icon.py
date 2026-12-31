#!/usr/bin/env python3
"""tools/drawer-icons/force.png: Force's drawer icon (29 Dec): the drawer's round tile (make_gallery_icon.py's
gradient, rim, sheen and shadow) in deep blue to violet, two rings spreading from under a fingertip. Then
make_drawer_icons.py force, make sure icon_force.c is in tools/deflate_icons.py, and run that.

Run: python3 tools/make_force_icon.py   (stdlib + numpy only)"""
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import make_gallery_icon as g  # noqa: E402

g.OUT = g.OUT.with_name("force.png")
g.TOP, g.BOT = (0x6E, 0x8B, 0xFF), (0x5B, 0x2B, 0xE0)


def paths():
    c, r = (12, 10.4), 1.1                     # the tip: a solid finger from below, its round end in the middle
    tip = [(c[0] - r, 21.0), (c[0] - r, c[1])] + g.arc_pts(*c, r, np.pi, 2 * np.pi) + g.arc_pts(c[0], 21.0, r, 0, np.pi)
    a = 0.62                                    # the rings are open below, where the finger comes in
    return [tip] + [g.arc_pts(*c, q, np.pi / 2 + k, 2.5 * np.pi - k, 60) for q, k in ((5.4, a), (9.4, a * 0.8))]


g.glyph_paths = paths

if __name__ == "__main__":
    g.main()
