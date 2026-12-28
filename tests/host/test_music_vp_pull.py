"""27 Dec: a swipe down on the volume screen in Music goes back to the player.
The Volume panel (each speaker's slider) closes on a pull down to Now playing; a sideways drag on a slider stays the
slider's, a short move is a tap, a list scrolled down scrolls first. The side buttons' dimmed volume screen goes at
once on a swipe down, never while the ring is held. Neither ever sends a volume."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
M = (FW / "music.c").read_text()


class Decide(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "ml.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "music_logic.c"), "-lm"], check=True)
        L = ctypes.CDLL(str(so))
        L.music_vol_gesture.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_bool, ctypes.c_bool, ctypes.c_int]
        L.music_vp_pull_closes.argtypes = [ctypes.c_int] * 4 + [ctypes.c_bool]
        L.music_vp_pull_closes.restype = ctypes.c_bool
        L.music_vg_swipe_dismiss.argtypes = [ctypes.c_bool, ctypes.c_bool, ctypes.c_int, ctypes.c_int]
        L.music_vg_swipe_dismiss.restype = ctypes.c_bool
        cls.L = L

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def closes(self, dx, dy, row=True, y0=200, scroll=0):
        g = self.L.music_vol_gesture(dx, dy, True, row, 200)
        return self.L.music_vp_pull_closes(g, dy, y0, scroll, row)

    def test_swipe_down_closes(self):
        self.assertTrue(self.closes(0, 40, row=False))
        self.assertFalse(self.closes(5, 30, row=True))     # begun on a slider: never closes (27 Dec), the list scrolls
        self.assertTrue(self.closes(2, 20, row=False, y0=30, scroll=120))   # from the title strip, list scrolled down

    def test_slider_drag_does_not_close(self):
        self.assertFalse(self.closes(30, 12, row=True))    # within +-50 deg: the slider's
        self.assertFalse(self.closes(40, 25, row=True))

    def test_small_moves_do_not_close(self):
        self.assertFalse(self.closes(0, 6))
        self.assertFalse(self.closes(3, 8))

    def test_up_or_scrolled_list_does_not_close(self):
        self.assertFalse(self.closes(0, -40))
        self.assertFalse(self.closes(0, 40, y0=200, scroll=80))   # the list scrolls back first

    def test_volume_screen_swipe(self):
        V = 1   # MG_VERTICAL
        self.assertTrue(self.L.music_vg_swipe_dismiss(True, False, V, 30))
        self.assertFalse(self.L.music_vg_swipe_dismiss(True, True, V, 30))    # the ring held: never
        self.assertFalse(self.L.music_vg_swipe_dismiss(False, False, V, 30))  # not up: home as ever
        self.assertFalse(self.L.music_vg_swipe_dismiss(True, False, V, -30))
        self.assertFalse(self.L.music_vg_swipe_dismiss(True, False, 4, 30))   # a page swipe


def fn(sig):
    i = M.index(sig)
    return M[i:M.index("\n}\n", i)]


class Presence(unittest.TestCase):
    def test_wired_into_the_finger(self):
        d = fn("static void drag_tick(lv_timer_t *t)")
        self.assertIn("music_vp_pull_closes(g, dy, p0.y, (int)lv_obj_get_scroll_y(s_vp_list), sl >= 0)", d)
        self.assertIn("mode = D_VPDOWN;", d)
        self.assertIn("vp_apply_y(NULL, dy > 0 ? dy : 0);", d)
        self.assertIn("vp_pull_end(p.y - p0.y, ui_drag_velocity(&gy));", d)
        self.assertIn("music_vg_swipe_dismiss(s_vg_on && s_vg_dir >= 0, s_ring_held, g, dy)", d)

    def test_lands_on_now_playing_and_sends_nothing(self):
        e = fn("static void vp_pull_end(int dy, float v)")
        self.assertIn("ui_drag_past_half(", e)
        self.assertIn("go_page(PG_NOW, 0)", e)
        self.assertIn("gp_spring(&s_vp_y, vp_apply_y, NULL, s_vp_y, 0, v", e)   # springs back if let go early
        for f in ("static void vp_pull_end(int dy, float v)", "static void vp_apply_y(void *o, int32_t v)",
                  "static void vp_pulled_away(void *o)"):
            body = fn(f)
            for call in ("send_volume", "post_job", "sd_act", "sd_svol"):
                self.assertNotIn(call, body, f)

    def test_offset_in_psram(self):
        self.assertIn("EXT_RAM_BSS_ATTR static float s_vp_y;", M)


if __name__ == "__main__":
    unittest.main()
