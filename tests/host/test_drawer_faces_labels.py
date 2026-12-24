"""Owner's card, 23 Dec 7:36 AM: the Characters app is called Faces. 7:36 AM: "Make whatever text font styling we're
using for cameras standard for all text below an app icon": one drawer_label() for every tile, no tile of its own."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
NAV = (FW / "nav.c").read_text()


def strings(src):   # C string literals, comments dropped
    src = re.sub(r"//[^\n]*", "", re.sub(r"/\*.*?\*/", "", src, flags=re.S))
    return re.findall(r'"((?:[^"\\\n]|\\.)*)"', src)


class Faces(unittest.TestCase):
    def test_drawer_and_settings_say_faces(self):
        self.assertIn('&icon_pals, "Faces")', NAV)
        self.assertIn('m_choice(pg, "Faces", "Watch",', NAV)

    def test_no_visible_characters_left(self):
        for f in sorted(FW.glob("*.c")):
            for s in strings(f.read_text(errors="ignore")):
                self.assertNotIn("Characters", s, f.name)
        readme = (ROOT / "README.md").read_text()
        self.assertNotIn("Characters", readme)
        self.assertIn("### Faces", readme)


class OneLabelStyle(unittest.TestCase):
    def test_every_tile_uses_drawer_label(self):
        tile = NAV[NAV.index("static lv_obj_t *icon_tile("):]
        tile = tile[:tile.index("\n}\n")]
        self.assertIn("drawer_label(u, name)", tile)
        self.assertNotIn("set_style_text_font", tile)          # no tile of its own (Characters had 26 px)
        self.assertNotIn("letter_space", tile)
        self.assertNotIn("TILE_PALS", tile)

    def test_the_style(self):
        lab = NAV[NAV.index("static lv_obj_t *drawer_label("):]
        lab = lab[:lab.index("\n}\n")]
        self.assertIn("APP_LABEL_FONT, 0xF2F2F2", lab)
        self.assertIn("ui_backdrop_text_shadow(l)", lab)
        self.assertIn("lv_obj_set_style_text_letter_space(l, 0, 0)", lab)


if __name__ == "__main__":
    unittest.main()
