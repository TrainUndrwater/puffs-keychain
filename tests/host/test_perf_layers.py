"""perf/30fps (13 Dec): no needless see-through layers.

LVGL's clip_corner makes two ARGB layers (top and bottom corner bands) for an object's
children on every strip it crosses, children or not. An image rounds its own corners from
its radius (lv_image.c: draw_dsc.clip_radius), so on a childless image clip_corner is pure
cost. Only objects whose children must be clipped keep it."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


class ClipCorner(unittest.TestCase):
    def test_only_objects_with_children_clip(self):
        uses = {}
        for f in FW.glob("*.c"):
            for m in re.finditer(r"lv_obj_set_style_clip_corner\((.+?), true, 0\);", f.read_text()):
                uses.setdefault(f.name, []).append(m.group(1))
        # the slider pill clips its fill; the Pals progress track clips its bar; the Volume panel
        # clips its children only while it folds (Sonos thread, dev 461b91a), and is switched off after
        self.assertEqual(uses, {"music.c": ["s->pill", "s_vp"], "nav.c": ["pl->track"]})
        self.assertIn("lv_obj_set_style_clip_corner(s_vp, false, 0);", (FW / "music.c").read_text())

    def test_music_pictures_keep_their_radius(self):
        m = (FW / "music.c").read_text()
        self.assertIn("lv_obj_set_style_radius(s_art, 24, 0);", m)
        self.assertIn("lv_obj_set_style_radius(img, THUMB_R, 0);", m)
        self.assertIn("lv_obj_set_style_radius(img, 10, 0);", m)


if __name__ == "__main__":
    unittest.main()
