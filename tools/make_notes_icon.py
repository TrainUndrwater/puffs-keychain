#!/usr/bin/env python3
"""tools/drawer-icons/notes.png: the voice notes app's drawer icon: the drawer's round tile
(make_gallery_icon.py's gradient, rim, sheen and shadow) in the recording red, with Lucide's "audio-lines" glyph
(lucide.dev, ISC licence: six upright strokes on its 24-unit grid). Then make_drawer_icons.py.

Run: python3 tools/make_notes_icon.py   (stdlib + numpy only)"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import make_gallery_icon as g  # noqa: E402

LINES = [(2, 10, 14), (6, 6, 18), (10, 3, 21), (14, 8, 16), (18, 5, 19), (22, 10, 14)]   # x, top, foot

g.OUT = g.OUT.with_name("notes.png")
g.TOP, g.BOT = (0xFF, 0x6A, 0x5E), (0xE5, 0x28, 0x1E)
g.glyph_paths = lambda: [[(x, a), (x, b)] for x, a, b in LINES]

if __name__ == "__main__":
    g.main()
