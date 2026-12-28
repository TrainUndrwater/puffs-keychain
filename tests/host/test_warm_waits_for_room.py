"""26 Dec 21:07:48 real log: as Music closed, the face took its frames back (PSRAM free 63 KB, largest 51 KB) and the
Alerts warm picture was made anyway ("alerts warm: list 2 ms, picture 41 ms, 12 rows, PSRAM largest 51 KB"). The
picture now waits until the face has its frames (lent to none) and 300 KB of PSRAM stays free after it, checked at
the list step and again at the picture step. alerts_ahead_logic.c is compiled and run here."""
import ctypes, pathlib, subprocess, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
WATCH = (FW / "watch.c").read_text()
KB = 1024
PIC = 466 * 466 * 2
GO, LENT, ROOM = 0, 1, 2
MUSIC, GALLERY, CAMERA = 16, 2, 1


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i)]


class WarmPic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        so = d / "warm.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-I", str(FW), "-o", str(so),
                        str(FW / "alerts_ahead_logic.c"), str(FW / "drag_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.alerts_warm_pic.argtypes = [ctypes.c_uint, ctypes.c_bool, ctypes.c_longlong, ctypes.c_bool]
        cls.lib.alerts_warm_pic.restype = ctypes.c_int

    def pic(self, lent=0, out=False, free=2000 * KB, held=False):
        return self.lib.alerts_warm_pic(lent, out, free, held)

    def test_the_2107_case_is_skipped(self):
        # frames back, PSRAM free 63 KB: with the block already held or not, nothing near 300 KB is left
        self.assertEqual(self.pic(free=63 * KB, held=True), ROOM)
        self.assertEqual(self.pic(free=63 * KB + PIC, held=False), ROOM)

    def test_lent_frames_wait_whatever_the_room(self):
        for who in (MUSIC, GALLERY, CAMERA, MUSIC | GALLERY):
            self.assertEqual(self.pic(lent=who, free=4000 * KB), LENT)
        self.assertEqual(self.pic(out=True, free=4000 * KB), LENT)   # coming back: not yet home

    def test_300_kb_left_after_the_picture(self):
        self.assertEqual(self.pic(free=PIC + 300 * KB), GO)
        self.assertEqual(self.pic(free=PIC + 300 * KB - 1), ROOM)
        self.assertEqual(self.pic(free=300 * KB, held=True), GO)
        self.assertEqual(self.pic(free=300 * KB - 1, held=True), ROOM)


class Wiring(unittest.TestCase):
    def test_both_steps_check(self):
        self.assertIn('warm_pic_room("list")', body(WATCH, "static void warm_fill(void)"))
        pic = body(WATCH, "static void warm_picture(void)")
        self.assertIn('warm_pic_room("picture")', pic)
        self.assertLess(pic.index('warm_pic_room("picture")'), pic.index("pull_pic_take()"))

    def test_one_log_line_per_skip_reason(self):
        b = body(WATCH, "static bool warm_pic_room(const char *step)")
        self.assertIn("lent = sprites_lent_to()", b)
        self.assertIn("alerts_warm_pic(lent, sprites_frames_released()", b)
        self.assertIn("r != s_warm_skip_said", b)
        self.assertEqual(b.count("use_log("), 1)

    def test_skip_retries_later_and_the_list_may_still_be_built(self):
        tick = body(WATCH, "static void warm_tick(bool home_free)")
        self.assertNotIn("warm_fill();", tick)   # 27 Dec: not made at idle (ALERTS_AHEAD_IDLE 0); its skip rule kept for later
        pic = body(WATCH, "static void warm_picture(void)")
        skip = pic[:pic.index("int64_t t1")]
        self.assertIn("bigbuf_drop(s_pull_spare)", skip)   # its block back to the heap
        self.assertIn("s_warm_tried = false", skip)
        self.assertIn("s_warm_fail_ms = now_ms()", skip)


if __name__ == "__main__":
    unittest.main()
