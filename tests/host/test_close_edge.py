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
        self.assertIn("close_edge_start(p.y, 466)", cb)
        self.assertNotIn("p.y > 380", cb)
        self.assertIn("close_swipe_ok(p.x - x0, p.y - g.p0)", cb)
        self.assertIn("ok && go_dir ==", cb)
        self.assertIn("#define UI_CLOSE_STRIP_Y (466 - CLOSE_EDGE_PX)", (FW / "ui_drag.h").read_text())
        self.assertIn("lv_obj_set_pos(strip, 0, UI_CLOSE_STRIP_Y);", (FW / "haptic_lab.c").read_text())


if __name__ == "__main__":
    unittest.main()
