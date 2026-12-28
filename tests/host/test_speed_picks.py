"""Speed picks (owner, 16 Dec 7:31 PM): each one stays in the build."""
import pathlib
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware"


class PalRedrawsOnlyWhatMoved(unittest.TestCase):
    """The pal's new frame redraws only the box that differs from the one on screen."""
    def test_box(self):
        s = (FW / "main" / "sprites.c").read_text()
        self.assertIn("static bool changed_box(int slot, lv_area_t *box)", s)
        self.assertIn("face_inv(&box);", s)   # (less the talking bar's middle when it's up: test_talkbar_te.py)
        self.assertIn("lv_obj_invalidate_area(s_img, box);", s)
        self.assertIn("lv_image_get_src(s_img) == &s_live", s)


if __name__ == "__main__":
    unittest.main()
