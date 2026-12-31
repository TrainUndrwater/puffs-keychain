#!/usr/bin/env python3
"""tools/drawer-icons/alerts.png: Alerts' drawer icon (29 Dec: Alerts is an app now, Now has the pull down): the
drawer's round tile (make_gallery_icon.py's gradient, rim, sheen and shadow) in the alerts' orange, Lucide's bell
(ISC licence). Then make_drawer_icons.py alerts and tools/deflate_icons.py.

Run: python3 tools/make_alerts_icon.py   (stdlib + numpy only)"""
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import make_gallery_icon as g  # noqa: E402

g.OUT = g.OUT.with_name("alerts.png")
g.TOP, g.BOT = (0xFF, 0xC0, 0x4D), (0xFF, 0x9F, 0x0A)


def paths():
    dome = g.arc_pts(12, 8, 6, np.pi, 2 * np.pi, 30)
    right = [(18, 8), (18.25, 11.2), (19.1, 13.6), (20.74, 15.33)]
    left = [(3.26, 15.33), (4.9, 13.6), (5.75, 11.2), (6, 8)]
    base = [(20.74, 15.33), (20.7, 16.4), (20, 17), (4, 17), (3.3, 16.4), (3.26, 15.33)]
    clapper = g.arc_pts(12, 20, 2, 0.15 * np.pi, 0.85 * np.pi, 12)
    return [left + dome + right + base, clapper]


g.glyph_paths = paths

if __name__ == "__main__":
    g.main()
