"""Gallery swipe (owner, 23 Dec 7:35 AM: "Swiping left and right in the gallery is super janky. The carousel progress
bubbles should be at the bottom of the screen"). The log: page 4-6 fps and every open "didn't open (no decode)": the
glass size (466) was past the decoder's widest (464), so three thumbnails were scaled 3x every frame. Now: 464, shown
exactly 1:1; the neighbours decoded full size once it lands (the pal's frames lent for room); the dots at the bottom."""
import math
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
G = (FW / "gallery.c").read_text()
GL = (FW / "gallery_logic.h").read_text()
CAM = (FW / "cam_alert_logic.h").read_text()
PAGER = (FW / "ui_pager.h").read_text()


def num(src, name):
    return int(re.search(r"#define " + name + r"\s+(\d+)", src).group(1))


class Decode(unittest.TestCase):
    def test_glass_size_decodes(self):
        glass = num(GL, "GALLERY_GLASS")
        self.assertLessEqual(glass, num(CAM, "CAM_ALERT_PX"))   # decode_crop refuses side > CAM_ALERT_PX
        self.assertEqual(glass % 16, 0)

    def test_exactly_one_to_one(self):
        self.assertIn("side == GALLERY_GLASS ? 256 :", GL)
        self.assertIn("lv_image_set_scale(s_vimg, px_scale(side));", G)
        self.assertNotIn("256 * 466 / side", G)


class Neighbours(unittest.TestCase):
    def test_decoded_once_never_while_moving(self):
        nb = G[G.index("static bool nb_next(void)"):G.index("static void worker(void *arg)")]
        self.assertIn("!s_paging && !s_growing", nb)
        self.assertIn("camplay_decode_scaled", nb)
        self.assertIn("if (nb_next()) continue;", G)

    def test_swipe_moves_the_ready_pictures(self):
        side = G[G.index("static lv_obj_t *side_make("):G.index("static void page_begin(")]
        self.assertIn("lv_image_set_src(im, &s_nbdsc[k]);", side)
        self.assertIn("px_scale(s_nbdsc[k].header.w)", side)

    def test_landing_takes_the_ready_one(self):
        vs = G[G.index("static void view_show(int i)"):G.index("// The grow without LVGL's scaling")]
        self.assertIn("s_full = s_nb[nk];", vs)
        self.assertIn("s_want_full = s_full ? 0 : s_tile_id[i];", vs)

    def test_pal_lent_and_given_back(self):
        self.assertIn("if (s_pal_lent) arena_lend(SPR_LEND_GVIEW, true);", G)
        close = G[G.index("static void view_close(void)"):G.index("// Swipe down to put it back")]
        self.assertIn("arena_lend(SPR_LEND_GVIEW, false)", close)
        self.assertIn("nb_drop(0);", close)
        self.assertIn("nb_drop(1);", close)

    def test_logged(self):
        self.assertIn('sides %s/%s', G)
        self.assertIn('"gallery: %s ready in %d ms (%d px)"', G)


class Dots(unittest.TestCase):
    def test_at_the_bottom_under_the_caption(self):
        dots = G[G.index("static void view_dots(void)"):G.index("static void grow_frame_cb(lv_event_t *e);")]
        self.assertNotIn("LV_ALIGN_TOP_MID", dots)            # the shared place: ui_dots_create's, at the bottom
        y = num(PAGER, "UI_DOTS_Y")
        cap_bottom = 466 - num(G, "CAP_BOTTOM")
        self.assertGreater(y, 233)
        self.assertGreaterEqual(y, cap_bottom + 8)            # clear of the caption
        w = (num(GL, "GALLERY_DOTS") - 1) * 2 * num(PAGER, "UI_DOT_W") + num(PAGER, "UI_DOT_LONG")
        half = math.sqrt(233 ** 2 - (y + 10 - 233) ** 2)
        self.assertLessEqual(w / 2 + 8, half)                 # inside the round glass, 8 px to spare


if __name__ == "__main__":
    unittest.main()
