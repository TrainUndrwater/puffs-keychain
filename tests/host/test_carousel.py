"""One carousel for every side-by-side screen (owner, 23 Dec 8:10 AM: "it snaps back to where I was dragging from and
then displays the full screen image ... this should just follow the same carousel paradigm as the music switcher. So
the dragging paradigm should just be a standard library used by both things"). ui_carousel: 1:1 follow, the ends
stretch, the flick projected one page a swipe, Sonos' spring, the new page shown only after the spring settles."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
G = (FW / "gallery.c").read_text()
M = (FW / "music.c").read_text()
C = (FW / "ui_carousel.c").read_text()


def fn(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i)]


class PageChoice(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        c = Path(cls.tmp.name) / "c.c"
        c.write_text('#include "ui_carousel_logic.h"\nint pick(float r, int s, int n, float w) { return ui_carousel_page_after(r, s, n, w); }\n')
        so = Path(cls.tmp.name) / "c.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-I", str(FW), "-o", str(so), str(c)], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.L.pick.argtypes = [ctypes.c_float, ctypes.c_int, ctypes.c_int, ctypes.c_float]

    def test_one_page_a_swipe_never_past_the_ends(self):
        p = lambda rest, start, n=5: self.L.pick(rest, start, n, 466.0)
        self.assertEqual(p(-466 * 2 - 100, 2), 2)       # under half a page: back
        self.assertEqual(p(-466 * 2 - 300, 2), 3)       # past half: the next
        self.assertEqual(p(-466 * 2 + 300, 2), 1)       # the other way: the last one
        self.assertEqual(p(-466 * 9, 2), 3)             # a hard flick: still one page
        self.assertEqual(p(500, 0), 0)                  # past the first
        self.assertEqual(p(-466 * 9, 4), 4)             # past the last


class BothUseIt(unittest.TestCase):
    def test_music(self):
        self.assertIn("ui_carousel_follow(off0 + dx, PAGES, PAGE_W)", M)
        self.assertIn("ui_carousel_target(s_off, v, start_page, PAGES, PAGE_W)", M)
        self.assertIn("ui_carousel_settle(&s_off, strip_apply, NULL, s_off, page, PAGE_W, v)", M)
        self.assertNotIn("gp_rubber(x, PAGE_W)", M)

    def test_gallery(self):
        self.assertIn("ui_carousel_follow(-s_cur * UI_PAGER_W + ui_drag_move(&s_pg, p.x), s_tiles, UI_PAGER_W)", G)
        self.assertIn("ui_carousel_target(s_pg_x, v, s_cur, s_tiles, UI_PAGER_W)", G)
        self.assertIn("ui_carousel_settle(&s_pg_x, page_apply, page_settled, s_pg_x, to, UI_PAGER_W, v)", G)
        for gone in ("page_exec", "page_done", "drag_rubber(off)", "s_pg_dir"):
            self.assertNotIn(gone, G)                   # no Gallery drag maths of its own

    def test_cameras_pager_too(self):
        P = (FW / "ui_pager.c").read_text()
        self.assertIn("ui_carousel_follow(pg->off0 + ui_drag_move(&pg->g, p.x), pg->n, UI_PAGER_W)", P)
        self.assertIn("ui_carousel_target(pg->off, v, pg->start, pg->n, UI_PAGER_W)", P)
        self.assertIn("ui_carousel_settle(pg, strip_apply, NULL, pg->off, page, UI_PAGER_W, v)", P)

    def test_one_spring(self):
        self.assertIn("-w * page", fn(C, "void ui_carousel_settle("))       # to the page itself (8:10: it ran the wrong way)
        self.assertIn("UI_CAROUSEL_RESPONSE, UI_CAROUSEL_DAMPING", C)


class SwapAfterTheSettle(unittest.TestCase):
    def test_new_page_only_when_settled(self):
        self.assertIn("view_show(to)", fn(G, "static void page_settled(void *o)"))
        self.assertNotIn("view_show", fn(G, "static void page_release(lv_point_t p)"))

    def test_strip_lines_up_with_the_swap(self):
        # page_apply puts the open one at x + cur * W: at x = -to * W the new one sits at 0, as view_show shows it
        self.assertIn("page_put(x + s_cur * UI_PAGER_W);", fn(G, "static void page_apply(void *o, int32_t x)"))

    def test_closing_stops_the_spring(self):
        self.assertIn("gp_spring_stop(&s_pg_x);", fn(G, "static void view_close(void)"))

    def test_finger_and_settle_logged_apart(self):
        self.assertIn("finger %.1f fps, settle %.1f fps", G)


class SidesOneToOne(unittest.TestCase):
    def test_neighbours_only_at_the_glass_size(self):
        nb = fn(G, "static bool nb_next(void)")
        self.assertIn("? GALLERY_GLASS : 0;", nb)
        self.assertNotIn("GALLERY_FULL", nb)
        self.assertIn("if (!side && s_pal_lent && !sprites_frames_released()) return false;", nb)


if __name__ == "__main__":
    unittest.main()
