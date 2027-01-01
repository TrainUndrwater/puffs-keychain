"""with the drawer's list scrolled to the bottom, a swipe down from the top did nothing; at the
top it closed. As on iOS: a pull that starts in the top strip (status pill, grabber, above any list) always closes the
app, wherever its list is scrolled; one that starts on the list scrolls it, and closes only with the list at its top.
One rule (drag_pull_is_app) for the drawer and every other app's shared pull."""
import ctypes
import pathlib
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
NAV = (FW / "nav.c").read_text()
BAND = 62   # APPS_CLIP: where the drawer's page starts


class TopStrip(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "d.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "drag_logic.c")], check=True)
        cls.f = ctypes.CDLL(str(so)).drag_pull_is_app
        cls.f.restype = ctypes.c_bool

    def test_top_middle_bottom(self):
        for scrolled in (0, 400, 900):   # list at its top, in the middle, at the bottom
            self.assertTrue(self.f(20, BAND, True, scrolled), scrolled)     # the strip: always the app's
            self.assertTrue(self.f(BAND - 1, BAND, True, scrolled), scrolled)
            self.assertEqual(self.f(200, BAND, True, scrolled), scrolled == 0)   # the list: only at its top
        self.assertTrue(self.f(200, BAND, False, 0))   # no list under the finger
        self.assertTrue(self.f(200, BAND, True, -12))  # elastic over-pull at the top

    def test_the_drawer_and_the_shared_pull_use_it(self):
        d = NAV[NAV.index("static void notes_drag_cb(lv_event_t *e)"):]
        d = d[:d.index("case LV_EVENT_PRESSING:")]
        self.assertIn("drag_pull_is_app(p.y, PD_TOP_BAND,", d)
        t = NAV[NAV.index("static void pull_down_tick(lv_timer_t *t)"):]
        self.assertIn("drag_pull_is_app(s_pd.p0.y, s_pd.chat ? CHAT_PAD_TOP_MIN : PD_TOP_BAND, true,", t[:t.index("s_pd.mode = 2;")])
        self.assertIn("#define PD_TOP_BAND APPS_CLIP", NAV)

    def test_the_feel_pad_keeps_its_drags(self):
        f = NAV[NAV.index("static void pd_find_scroller(lv_point_t p)"):]
        f = f[:f.index("\n}\n")]
        self.assertIn("UI_DRAG_OWN_VERTICAL)) { s_pd.top = false; return; }", f)
        self.assertNotIn("s_pd.top = lv_obj_get_scroll_y", f)


if __name__ == "__main__":
    unittest.main()
