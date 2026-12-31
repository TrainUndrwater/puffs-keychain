"""26 Dec, night: docked in the Z's, an install failed "no memory" (PSRAM largest 74 KB, 0 x 128 KB pieces): the face
held both fixed frame blocks. Opening Gallery remotely lent them and the install went through. Now the pull borrows
the face's frames itself (SPR_LEND_OTA) when the screen isn't awake, and always gives them back when it ends."""
import ctypes, pathlib, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
rd = lambda f: (FW / f).read_text()
MIN = 60 * 1000


def body(src, sig):
    i = src.index(sig)
    j = src.index("{", i)
    depth = 0
    for k in range(j, len(src)):
        depth += {"{": 1, "}": -1}.get(src[k], 0)
        if depth == 0:
            return src[j:k + 1]
    raise AssertionError(sig)


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "b.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(FW / "ota_retry_logic.c")], check=True)
        f = ctypes.CDLL(str(so)).ota_borrow_frames_ok
        f.argtypes = [ctypes.c_bool, ctypes.c_int64, ctypes.c_int]
        f.restype = ctypes.c_bool
        cls.f = f

    def test_BorrowsOnlyResting(self):
        self.assertTrue(self.f(False, 10 * MIN, 0))     # the Z's or the dot, the face holding both
        self.assertTrue(self.f(False, 2 * MIN, 1))      # one free: the second too
        self.assertFalse(self.f(True, 10 * MIN, 0))     # awake: the face may be on screen
        self.assertFalse(self.f(False, 30 * 1000, 0))   # touched half a minute ago
        self.assertFalse(self.f(False, 10 * MIN, 2))    # both free already: nothing to borrow


class WiredIn(unittest.TestCase):
    def test_HolderBit(self):
        self.assertIn("#define SPR_LEND_OTA     32u", rd("sprites.h"))
        sp = rd("sprites.c")
        self.assertIn('"Music", "install", "drawer icons" };', sp)
        self.assertIn("while (b < 6 && !((who >> b) & 1u)) b++;", sp)

    def test_BorrowBeforeTakeAndAlwaysGiveBack(self):
        o = rd("ota.c")
        pull = body(o, "static void pull_task(void *arg)")
        # 28 Dec: borrowed only as ota_face_take's last resort (test_ota_face.py), before any piece of the old ladder
        self.assertIn("static bool borrow_all(void) { return borrow_frames(s_still_all); }", o)
        self.assertLess(pull.index("ota_face_take(&ops"), pull.index("take_bufs(&buf, &buf2, &chunk);"))
        g = pull.index("give_frames_back(borrowed);")
        self.assertEqual(pull.count("give_frames_back("), 1)
        self.assertLess(pull.index("bigbuf_drop(buf);"), g)        # the blocks back to their slots first
        self.assertLess(g, pull.index("if (why) {"))                # before the failed / no-room end...
        self.assertLess(g, pull.index('report("got"'))              # ...and before the restart
        self.assertEqual(pull.count("vTaskDeleteWithCaps(NULL);"), 3)   # no other way out (27 Dec: the restart for room)
        self.assertNotIn("return;", pull[:g])

    def test_BorrowAndGiveBackBodies(self):
        o = rd("ota.c")
        b = body(o, "static bool borrow_frames(bool all)")
        self.assertIn("ota_borrow_frames_ok(app_screen_awake(), app_idle_ms(), bigbuf_fixed_free())", b)
        self.assertIn("arena_lend(SPR_LEND_OTA, true);", b)
        self.assertLess(b.index("arena_lend("), b.index("bsp_display_unlock();"))
        self.assertIn("i < 20 && bigbuf_fixed_free() < 2", b)   # ~1 s for the face task
        self.assertIn('"ota: borrowed the face\'s frames (free %d)"', b)
        gb = body(o, "static void give_frames_back(bool borrowed)")
        self.assertIn("arena_lend(SPR_LEND_OTA, false);", gb)
        self.assertIn('"ota: frames given back"', gb)

    def test_RestScreensStayAsTheyAre(self):
        # every rest stage is a full black cover on the top layer (the Z's ride on it): the face under it isn't seen
        a = rd("avatar.c")
        r = body(a, "void avatar_rest(int stage)")
        self.assertIn("rest_make();", r)
        self.assertIn("s_rest = lv_obj_create(lv_layer_top());", body(a, "static void rest_make(void)"))
        self.assertIn("lv_obj_set_style_bg_opa(s_rest, LV_OPA_COVER, 0);", body(a, "static void rest_make(void)"))
        self.assertNotIn("avatar_rest", body(rd("ota.c"), "static bool borrow_frames(bool all)"))


if __name__ == "__main__":
    unittest.main()
