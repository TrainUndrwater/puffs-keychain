"""Sheet #35 (12 Dec): choosing a pal of another size must not restart the keychain, and a pal
whose picture failed (PSRAM short) must not stay a name in a circle."""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
S = (FW / "sprites.c").read_text()
N = (FW / "nav.c").read_text()


def body(src, head):
    t = src[src.index(head):]
    return t[:t.index("\n}\n")]


class NoRestart(unittest.TestCase):
    def test_set_pal_asks_the_player(self):
        b = body(S, "bool sprites_set_pal(const char *pal)")
        self.assertNotIn("esp_restart", b)
        self.assertIn("s_resize_w = h.w;", b)
        # the size is asked for before the reopen, so no frame of the new pal is read at the old size
        self.assertLess(b.index("s_resize_w = h.w;"), b.index("s_reopen = true;"))

    def test_player_resizes_first(self):
        b = body(S, "static void player_task(void *arg)")
        loop = b[b.index("for (;;) {"):]
        self.assertLess(loop.index("if (s_resize_w)"), loop.index("if (s_close_req)"))
        self.assertIn("resize_buffers(nw, nh)", loop)
        self.assertIn("frame_bytes = (size_t)s_w * s_h * 2;", loop)
        # a restart only when the new size has no room even with the old freed
        r = loop[loop.index("if (s_resize_w)"):loop.index("if (s_close_req)")]
        self.assertIn("if (!resize_buffers(nw, nh))", r)

    def test_resize_frees_everything_sized_to_the_old_pal(self):
        b = body(S, "static bool resize_buffers(int nw, int nh)\n{")
        for s in ("lv_image_set_src(s_img, NULL);", "idle_cache_drop();", "heap_caps_free(s_buf[i]);",
                  "heap_caps_free(s_span[i]);", "heap_caps_free(s_talk_still[i]);", "heap_caps_free(s_stage);",
                  "s_talk_still_dir[0] = 0;", "lv_obj_set_size(s_img, s_w, s_h);",
                  "lv_obj_align(s_img, LV_ALIGN_BOTTOM_MID, pal_dx(), pal_dy());"):
            self.assertIn(s, b)
        # frees come before the new frames are taken
        self.assertLess(b.index("heap_caps_free(s_buf[i]);"), b.index("heap_caps_calloc(1, (size_t)nw * nh * 2"))
        # the picture lets go of the old buffers under the display lock before they're freed
        self.assertLess(b.index("lv_image_set_src(s_img, NULL);"), b.index("heap_caps_free(s_buf[i]);"))


class PickerRetries(unittest.TestCase):
    def test_failed_picture_is_asked_again(self):
        b = body(N, "static void pal_prep_task(void *arg)")
        self.assertNotIn("s_pal_tried[job.i] = true;", b)
        self.assertIn("s_pal_tried[job.i] = any;", b)


import ctypes, subprocess, tempfile


class TapToPick(unittest.TestCase):
    """Owner, 13 Dec 10:18 PM: the middle pal is the button. A swipe browses and never picks; a tap
    on a side pal brings it to the middle first."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "p.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "pals_logic.c")], check=True)
        cls.tap = ctypes.CDLL(str(so)).pals_tap_action

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_swipe_never_picks(self):
        for moved in (24, 40, 120, -24, -90):
            for x in (233, 120, 400):
                self.assertEqual(self.tap(moved, x, 224), 2, (moved, x))

    def test_middle_tap_picks(self):
        for moved in (0, 5, -12, 23):
            self.assertEqual(self.tap(moved, 233, 224), 0)
            self.assertEqual(self.tap(moved, 233 + 150, 100), 0)

    def test_side_tap_centres_first(self):
        self.assertEqual(self.tap(0, 440, 224), 1)
        self.assertEqual(self.tap(3, 30, 224), -1)

    def test_wired_in(self):
        sw = body(N, "static void pals_swipe_cb(lv_event_t *e)")
        self.assertIn("pals_tap_action(dx, p0.x, p0.y)", sw)
        self.assertIn("if (tap == 1 || tap == -1) s_pal_go = tap;", sw)
        # only a tap on the middle pal picks
        self.assertEqual(sw.count("pals_choose_cb(NULL)"), 1)
        self.assertLess(sw.index("if (tap == 0)"), sw.index("pals_choose_cb(NULL)"))
        self.assertNotIn("s_pal_btn", N)
        pick = body(N, "static void pals_choose_cb(lv_event_t *e)\n{")
        self.assertIn("go(s_home, LV_SCR_LOAD_ANIM_NONE);", pick)   # the current pal: home
        self.assertIn('"Picked"', pick)
        self.assertIn("PAL_PICK_GREEN", pick)

    def test_retired_hidden(self):
        r = body(N, "static bool pal_retired(const char *d)")
        self.assertIn('!strncmp(d, "tansy", 5)', r)
        for d in ('"pip"', '"flurry"', '"juniper"'):
            self.assertIn(d, N[N.index("RETIRED_DIR[]"):N.index("static bool pal_retired")])


if __name__ == "__main__":
    unittest.main()
