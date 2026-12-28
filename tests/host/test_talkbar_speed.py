"""The talking bar over a playing face (27 Dec, "talkbar 1": the face's loop 7.6 -> 10-15 s, draw 24 -> 40-46 ms,
card reads 7 -> 36-98 ms a frame). Two causes: the waveform redrew at the 60 a second tick, each a refresh of its
glass between face frames; and the bar stretched its 364x84 glass pixel by pixel in every strip. Now the strip joins
the face frame's own refresh, the bar has a full-size glass (its inside a row copy) and blurs at most every 500 ms
over a face. Two show commands split the cost on the device: "talkbar wave 0/1", "talkbar blur 0/1"."""
import ctypes
import pathlib
import subprocess
import tempfile
import time
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"


def read(name):
    return (FW / name).read_text()


class Look(ctypes.Structure):
    _fields_ = [("tint", ctypes.c_uint16), ("tint_a", ctypes.c_uint8), ("blur", ctypes.c_uint8),
                ("rim_a", ctypes.c_uint8), ("rim_top_a", ctypes.c_uint8)]


LOOK = Look(0x7BD0, 102, 14, 41, 97)


class StripWithFaceFrames(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "vc.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "voicechat_logic.c"), "-lm"], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.vc_strip_face_sync.restype = ctypes.c_bool
        cls.lib.vc_strip_face_sync.argtypes = [ctypes.c_bool, ctypes.c_int64, ctypes.c_int64]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_the_rule(self):
        f = self.lib.vc_strip_face_sync
        self.assertTrue(f(True, 10_000, 9_934))      # a face frame 66 ms ago: with the face's frames
        self.assertFalse(f(True, 10_000, 9_700))     # none for 300 ms (held, still): at the tick
        self.assertFalse(f(False, 10_000, 9_990))    # over Messages: at the tick, as before
        self.assertFalse(f(True, 10_000, 0))         # never a face frame

    def test_refreshes_a_second(self):
        # the face-only rule this file once held (~15 a second) is gone since the waveform became less smooth (27 Dec
        # evening): the cadence over a face is test_talkbar_smooth.py's. The rule here still says when that path applies.
        f = self.lib.vc_strip_face_sync
        self.assertTrue(f(True, 1000, 1000 - 66))

    def test_wired(self):
        vc = read("voicechat.c")
        self.assertIn("lv_display_add_event_cb(lv_display_get_default(), refr_start_cb, LV_EVENT_REFR_START, NULL);", vc)
        cb = vc[vc.index("static void refr_start_cb(lv_event_t *e)\n{"):]
        cb = cb[:cb.index("\n}\n")]
        self.assertIn("render_strip_at(now, true);", cb)
        self.assertIn("strip_step(now, !chat && !s_in_chat);", vc)
        tick = vc[vc.index("static void tick(lv_timer_t *tm)"):]
        tick = tick[:tick.index("\n}\n")]
        self.assertNotIn("render_strip(now)", tick)   # never straight from the tick: strip_step decides
        self.assertIn("bool sprites_face_frame_waiting(void) { return s_face_inv || s_face_refr; }", read("sprites.c"))

    def test_show_commands(self):
        n = read("nav.c")
        for c in ("talkbar wave 0", "talkbar wave 1", "talkbar blur 0", "talkbar blur 1"):
            self.assertIn(f'!strcmp(what, "{c}")', n)
        self.assertIn("if (what[8] == 'w') voicechat_demo_wave(on);", n)
        self.assertIn("else ui_frost_freeze_blur(!on);", n)
        self.assertIn("void voicechat_demo_wave(bool on) { s_wave_frozen = !on; if (on) timer_resume(); }", read("voicechat.c"))
        self.assertIn("void ui_frost_freeze_blur(bool on) { s_blur_frozen = on; }", read("ui_frost.c"))


class BarGlass(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "uf.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O2", "-I", str(FW), "-o", str(so), str(FW / "ui_frost_logic.c"), "-lm"],
                       check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.uf_bytes.restype = ctypes.c_size_t

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def glass(self, w, h, pic=None):
        g = (ctypes.c_uint8 * 128)()
        mem = (ctypes.c_uint8 * self.lib.uf_bytes(w, h))()
        self.lib.uf_init(g, w, h, mem)
        if pic is not None:
            self.lib.uf_set_pic(g, pic)
        return g, mem

    def test_the_bars_full_size_glass(self):
        w, h = 364, 84
        px = (ctypes.c_uint16 * (w * h))(*[(x * 37 + y * 101) & 0xFFFF for y in range(h) for x in range(w)])
        pic = (ctypes.c_uint16 * (w * h))()
        g1, m1 = self.glass(w, h)
        g2, m2 = self.glass(w, h, pic)
        for g in (g1, g2):
            self.lib.uf_capture(g, px, w, 0, 0, w - 1, h - 1)
            self.lib.uf_blur(g, ctypes.byref(LOOK))
        a = (ctypes.c_uint16 * (w * h))(*px)
        b = (ctypes.c_uint16 * (w * h))(*px)
        self.lib.uf_composite(g1, a, w, 0, 0, w - 1, h - 1, w, h, w, ctypes.byref(LOOK))
        self.lib.uf_composite(g2, b, w, 0, 0, w - 1, h - 1, w, h, w, ctypes.byref(LOOK))
        self.assertEqual(list(a[42 * w + 50:42 * w + 314]), list(b[42 * w + 50:42 * w + 314]))   # the inside: exact
        n = 30
        t = time.perf_counter()
        for i in range(n):
            self.lib.uf_composite(g1, a, w, 0, 0, w - 1, h - 1, w, h, w, ctypes.byref(LOOK))
        slow = (time.perf_counter() - t) / n
        t = time.perf_counter()
        for i in range(n):
            self.lib.uf_composite(g2, b, w, 0, 0, w - 1, h - 1, w, h, w, ctypes.byref(LOOK))
        fast = (time.perf_counter() - t) / n
        t = time.perf_counter()
        for i in range(n):
            self.lib.uf_blur(g2, ctypes.byref(LOOK))
        blur = (time.perf_counter() - t) / n
        print(f"\ntalkbar glass on the host: composite {slow * 1e6:.0f} us stretched, {fast * 1e6:.0f} us from pic; "
              f"blur+stretch {blur * 1e6:.0f} us (every 500 ms over a face)")
        self.assertLess(fast, slow)

    def test_the_rules(self):
        f = read("ui_frost.c")
        self.assertIn("#define UI_FROST_BAR_PIC 1", f)
        self.assertIn("#define UI_FROST_FACE_BAR_BLUR_MS 500", f)
        self.assertIn("#define UI_FROST_FACE_BAR_BLUR_ONCE 0", f)    # the next rung, off
        self.assertIn("#define UI_FROST_FACE_BAR_TINT_ONLY 0", f)    # the plain tint, off (never the default)
        self.assertIn("uint32_t every = face ? (bar ? UI_FROST_FACE_BAR_BLUR_MS : UI_FROST_FACE_BLUR_MS) : UI_FROST_BLUR_MS;", f)
        self.assertIn("bool hold = s_blur_frozen || (bar && face && UI_FROST_FACE_BAR_BLUR_ONCE) || holed;", f)
        self.assertIn("if (!tint && !hold && first && g->stale && !g->fresh && now - s->blur_ms >= every)", f)
        self.assertIn("uf_set_pic(&s->g, (uint16_t *)s->bar_mem);", f)   # its own block since 27 Dec (bar_pic_take)
        # PSRAM: the whole glass allocation stays under ~170 KB (the bar's copy ~60 KB of it)
        b = self.lib.uf_bytes
        total = b(364, 84) + 3 * b(84, 84) + 3 * 84 * 84 * 2 + 364 * 84 * 2
        self.assertLessEqual(total, 170 * 1024)


if __name__ == "__main__":
    unittest.main()
