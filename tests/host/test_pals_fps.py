"""Owner, 16 Dec: improve the character switcher's fps. pal_layout() reordered the pictures on
every frame of a swipe; each reorder invalidates the whole 466 x 466 row (the perf log showed
"redrawn areas 0,0-465,465" while swiping Pals). Now only when the order changes."""
import re
import unittest
from pathlib import Path

NAV = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "nav.c").read_text()


class PalsReorderOnlyOnChange(unittest.TestCase):
    def layout(self):
        i = NAV.index("static void pal_layout(int32_t dx)\n{")
        return NAV[i:NAV.index("\n}\n", i)]

    def test_guarded(self):
        body = self.layout()
        g = body.index("if (lv_obj_get_index(s_pal_img[front]) != ci - 1 || lv_obj_get_index(s_pal_none[front]) != ci - 2) {")
        for call in ("lv_obj_move_foreground(s_pal_none[front]);", "lv_obj_move_foreground(s_pal_img[front]);",
                     "lv_obj_move_foreground(s_pal_check);"):
            self.assertGreater(body.index(call), g)
        self.assertEqual(len(re.findall(r"lv_obj_move_foreground", body)), 3)

    def test_glide_measured(self):
        self.assertIn("static void pal_slide_exec(void *o, int32_t v) { (void)o; s_anim_steps++; pal_layout(v); }", NAV)
        self.assertIn('anim_clock_log("pals glide");', NAV)


if __name__ == "__main__":
    unittest.main()
