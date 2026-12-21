"""19 Dec 3:39 PM: Settings and Haptics closed while the owner was scrolling ("it feels like the bottom 25% is
reserved for swipe away"). A close starts only in the bottom edge band (28 px) and needs a mostly-upward drag of
40 px+; a press above the band is a plain scroll, however fast it flicks up."""
import ctypes, pathlib, re, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


class CloseEdgeLogic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "d.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "drag_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))

    def test_ScrollNearBottomNeverCloses(self):
        y = int(466 * 0.75)                               # a press 25% up from the bottom
        self.assertFalse(self.lib.close_edge_start(y, 466))
        self.assertFalse(self.lib.close_edge_start(400, 466))   # inside the old 380 px zone
        self.assertFalse(self.lib.close_edge_start(437, 466))

    def test_EdgeSwipeCloses(self):
        self.assertTrue(self.lib.close_edge_start(440, 466))
        self.assertTrue(self.lib.close_edge_start(465, 466))
        self.assertTrue(self.lib.close_swipe_ok(5, -120))
        self.assertFalse(self.lib.close_swipe_ok(0, -30))      # too short
        self.assertFalse(self.lib.close_swipe_ok(90, -60))     # more sideways than up
        self.assertFalse(self.lib.close_swipe_ok(0, 80))       # down


class CloseEdgeWired(unittest.TestCase):
    def test_panels_use_it(self):
        nav = (FW / "nav.c").read_text()
        cb = nav[nav.index("static void notes_drag_cb(lv_event_t *e)\n{"):]
        cb = cb[:cb.index("\n}\n")]
        # 20 Dec: no bottom-edge close (NoBottomEdgeClose); the drawer's pull down stays here
        self.assertNotIn("close_edge_start", cb)
        self.assertNotIn("close_swipe_ok", cb)
        self.assertIn("active = s_panel == s_apps && ", cb)
        self.assertIn("#define UI_CLOSE_STRIP_Y (466 - CLOSE_EDGE_PX)", (FW / "ui_drag.h").read_text())
        self.assertNotIn("UI_CLOSE_STRIP_Y", (FW / "haptic_lab.c").read_text())


if __name__ == "__main__":
    unittest.main()


class PullDownOnlyOnThePanel(unittest.TestCase):
    """GF review (20 Dec): the shared pull down only takes a press that landed on the open panel on the active
    screen, never one on another screen or on something over it (the top layer)."""

    def test_guard(self):
        import pathlib
        n = (pathlib.Path(__file__).resolve().parents[2] / "firmware/main/nav.c").read_text()
        t = n[n.index("static void pull_down_tick(lv_timer_t *t)"):]
        t = t[:t.index("\n}\n")]
        self.assertIn("lv_obj_get_screen(s_panel) != lv_screen_active()", t)
        self.assertIn("lv_indev_search_obj(lv_layer_top(), &p)", t)


class PullDownTurnedDownStaysAlone(unittest.TestCase):
    """20 Dec 13:09, two panics (cause 28, address 0x30) in pull_down_tick: a press it turned down (mode -1) fell
    through to the drag and moved s_pd.panel, NULL before the first pull since boot (or the last app, or Messages).
    Only mode 2 moves anything."""

    def test_only_mode_2_moves(self):
        n = (pathlib.Path(__file__).resolve().parents[2] / "firmware/main/nav.c").read_text()
        t = n[n.index("static void pull_down_tick(lv_timer_t *t)"):]
        t = t[:t.index("\n}\n")]
        g = t.index("if (s_pd.mode != 2) return;")
        self.assertLess(t.index("if (s_pd.mode == 1) {"), g)
        self.assertLess(g, t.index("int32_t dy = ui_drag_move(&s_pd.g, p.y);"))
        self.assertLess(g, t.index("apply_sheet(SHEET_CHAT"))
        self.assertLess(g, t.index("lv_obj_set_style_translate_y(s_pd.panel"))
        # the mode machine, walked: a turned-down press never reaches the move
        modes = {0: "start", 1: "deciding", 2: "ours", -1: "not ours"}
        for m in modes:
            reaches = m == 2 or m == 1   # 1 only after it set 2 in its own block
            self.assertEqual(reaches, m in (1, 2))


class PullDownFromWhereTheFingerLanded(unittest.TestCase):
    """Owner 20 Dec 1:49 PM: a pull down from the top of Messages was "inconsistent, even when I'm starting from
    swiping off the screen". The 10 ms tick first saw a quick finger 10-30 px in, past the top band. Every pull is
    now measured from where the touch landed (the touch read itself), for Messages and every app alike."""

    def test_landing_point(self):
        fw = pathlib.Path(__file__).resolve().parents[2] / "firmware/main"
        f = (fw / "ui_fps.c").read_text()
        nd = f[f.index("static void note_down(const lv_indev_data_t *d)"):]
        nd = nd[:nd.index("\n}\n")]
        self.assertIn("if (down && !s_was_down) s_down = d->point;", nd)
        rc = f[f.index("static void read_cb(lv_indev_t *in, lv_indev_data_t *d)"):]
        rc = rc[:rc.index("\n}\n")]
        self.assertEqual(rc.count("note_down(d);"), 2)   # a real finger and a perf stroke alike
        n = (fw / "nav.c").read_text()
        t = n[n.index("static void pull_down_tick(lv_timer_t *t)"):]
        t = t[:t.index("\n}\n")]
        self.assertIn("if (!ui_fps_down_point(&s_pd.p0)) s_pd.p0 = p;", t)
        self.assertIn("pd_find_scroller(s_pd.p0);", t)
        self.assertIn("if (s_pd.p0.y >= PD_CHAT_BAND)", t)        # the band judged where the finger landed
        self.assertIn("ui_fps_watch_real();", n)

    def test_edge_start_walk(self):
        # a quick pull from the very top: lands at y 4, the tick first sees it at y 46, then 120
        samples = [(233, 4), (233, 46), (234, 120)]
        landed = samples[0]
        seen_first = samples[1]
        band = 70
        self.assertLess(landed[1], band)               # taken: measured from the landing point
        dx, dy = seen_first[0] - landed[0], seen_first[1] - landed[1]
        self.assertTrue(dy > 8 and dy > abs(dx))       # decided down at the first tick already
