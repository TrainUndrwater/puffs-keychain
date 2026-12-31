"""A screenshot holds one frame for the whole shot (27 Dec: a Faces screenshot came out in three bands offset at
y 180 and 300, multiples of SHOT_PART_ROWS 60: the shot is drawn 60 rows at a time while the screen keeps drawing, and
the Faces preview (sprites_guest) kept playing under SPRITES_HOLD_SHOT, which only home's face obeyed). Now the preview
waits too, home's face takes no frame at all during a shot, the hold is re-armed per strip and ends by itself 3 s after
the last arm (a failed shot never freezes the face), and each shot logs "screenshot: frame held N ms" once."""
import ctypes, pathlib, re, subprocess, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
SPR = (FW / "sprites.c").read_text()
SYNC = (FW / "sync.c").read_text()

DRIVER = r'''
#include "shot_hold_logic.h"
int on(int asked, long long armed, long long now) { return shot_hold_on(asked, armed, now); }
int take(int cut) { return shot_hold_take(cut); }
long long max_us(void) { return SHOT_HOLD_MAX_US; }
'''


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i)]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "t.c").write_text(DRIVER)
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Werror", f"-I{FW}", "-o", str(d / "t.so"),
                        str(d / "t.c")], check=True)
        cls.L = ctypes.CDLL(str(d / "t.so"))
        cls.L.on.argtypes = [ctypes.c_int, ctypes.c_longlong, ctypes.c_longlong]
        cls.L.max_us.restype = ctypes.c_longlong

    def test_bound_is_three_seconds(self):
        self.assertEqual(self.L.max_us(), 3000000)

    def test_holds_while_armed_then_ends(self):
        self.assertTrue(self.L.on(1, 1000, 1000))
        self.assertTrue(self.L.on(1, 1000, 1000 + 3000000))
        self.assertFalse(self.L.on(1, 1000, 1000 + 3000001))   # a stuck shot: the face moves again
        self.assertFalse(self.L.on(0, 1000, 1000))              # not asked
        self.assertFalse(self.L.on(1, 0, 5))                    # never armed

    def test_cut_hold_not_taken_again(self):
        self.assertTrue(self.L.take(0))
        self.assertFalse(self.L.take(1))


class Presence(unittest.TestCase):
    def test_faces_preview_waits_for_a_shot(self):
        i = SPR.index("if (g_f) {\n            if (s_guest_still || shot_held())")
        guest = SPR[i:i + 700]
        self.assertIn("if (shot_held()) {", guest)
        self.assertIn("continue; }", guest[guest.index("shot_held()"):])
        # before the frame is read or shown
        self.assertLess(i + guest.index("shot_held()"), SPR.index("guest_show(slot, first);", i))

    def test_home_face_takes_no_frame_in_a_shot(self):
        i = SPR.index("if (shot_held()) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }   // a screenshot: no frame at all")
        self.assertLess(i, SPR.index("if ((s_paused || held()) && !listen_anim"))

    def test_hold_clock_and_once_log(self):
        h = body(SPR, "void sprites_hold(uint16_t bit, bool on)")
        self.assertIn("g_snap_armed = now", h)
        self.assertIn("shot_hold_take(g_snap_cut)", h)
        self.assertIn("shot_note(now, false)", h)
        sh = body(SPR, "static bool shot_held(void)")
        self.assertIn("shot_hold_on(true, g_snap_armed, now)", sh)
        self.assertIn("s_hold &= ~SPRITES_HOLD_SHOT", sh)
        self.assertIn("shot_note(now, true)", sh)
        n = body(SPR, "static void shot_note(int64_t now, bool cut)")
        self.assertIn('"screenshot: frame held %d ms', n)
        self.assertIn("g_snap_t0 = 0", n)
        self.assertIn("shot_held();", body(SPR, "static bool held(void)"))

    def test_shot_rearms_per_strip_and_releases(self):
        t = body(SYNC, "static void shot_task(void *arg)")
        loop = t[t.index("for (int32_t y = 0; ok && y < h; y += SHOT_PART_ROWS)"):]
        self.assertLess(loop.index("sprites_hold(SPRITES_HOLD_SHOT, true)"), loop.index("shot_strip_lvgl("))
        self.assertIn("sprites_hold(SPRITES_HOLD_SHOT, false)", t)
        self.assertEqual(int(re.search(r"#define SHOT_PART_ROWS (\d+)", SYNC).group(1)), 60)

    def test_a_late_strip_never_ends_them_for_good(self):   # 29 Dec: every shot failed till a restart, 112 KB lost a try
        f = body(SYNC, "static bool shot_strip_lvgl(")
        self.assertIn("if (stuck && xSemaphoreTake(done, 0) == pdTRUE) { stuck = false; lv_draw_buf_destroy(j.buf); }", f)
        self.assertIn("!= pdTRUE) { lv_draw_buf_destroy(buf); return false; }", f)
        self.assertIn("else if (!ok) lv_draw_buf_destroy(buf);", f)
        h = body(SYNC, "static esp_err_t h_screen(httpd_req_t *req)")
        self.assertLess(h.index('nav_show("awake");'), h.index("lv_draw_buf_create("))


if __name__ == "__main__":
    unittest.main()
