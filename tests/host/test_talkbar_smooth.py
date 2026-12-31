"""The waveform smooth again over a playing face (27 Dec: the waveform had become less smooth than it
used to be). talkbar-fast drew it only inside face frames (~15 a second). Now, with the bar's glass a stored copy
and face frames skipping its middle, the band has its own refreshes again (VC_STRIP_FACE_HZ, 60 = every LVGL
refresh), each only the pills' box, with no glass capture or blur and nothing under it drawn (the band's cover),
folded into a face frame's refresh when one is waiting or due."""
import ctypes
import pathlib
import random
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
WAIT, NOW, FOLD = 0, 1, 2


def read(name):
    return (FW / name).read_text()


def body(src, head):
    b = src[src.index(head):]
    return b[:b.index("\n}\n")]


def define(src, name):
    for line in src.splitlines():
        p = line.split()
        if len(p) >= 3 and p[0] == "#define" and p[1] == name:
            return int(p[2])
    raise KeyError(name)


class Look(ctypes.Structure):
    _fields_ = [("tint", ctypes.c_uint16), ("tint_a", ctypes.c_uint8), ("blur", ctypes.c_uint8),
                ("rim_a", ctypes.c_uint8), ("rim_top_a", ctypes.c_uint8)]


class Cadence(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "vc.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "voicechat_logic.c"), "-lm"], check=True)
        cls.lib = ctypes.CDLL(str(so))
        f = cls.lib.vc_wave_face_step
        f.restype = ctypes.c_int
        f.argtypes = [ctypes.c_int64] * 4 + [ctypes.c_bool, ctypes.c_int]
        cls.lib.vc_strip_rect.restype = ctypes.c_bool
        cls.lib.vc_strip_rect.argtypes = [ctypes.POINTER(ctypes.c_uint8), ctypes.c_float, ctypes.POINTER(ctypes.c_int)]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_second(self, hz, face_ms=66, refr_ms=20, tick_ms=16, late=()):
        """A second of the bar over a playing face: the 16 ms tick, LVGL's 20 ms refresh period, face frames asked
        for every face_ms (frame numbers in late come 40 ms late). Returns draw times, own refreshes, folded."""
        step = self.lib.vc_wave_face_step
        face_inv, inv, want = False, False, False
        face_seen = last = fold = 0
        draws, own, folded, last_refr = [], 0, 0, -refr_ms
        face_at = sorted(1000 + n * face_ms + (40 if n in late else 0) for n in range(0, 1000 // face_ms + 2))
        for t in range(1000, 2000):
            if t in face_at:
                face_inv = True
            if t % tick_ms == 0:
                a = step(t, last, face_seen, fold, face_inv, hz)
                if a == NOW:
                    fold, want, inv, last = 0, True, True, t
                elif a == FOLD:
                    fold = fold or t
                    want = True
            if (inv or face_inv) and t - last_refr >= refr_ms:   # LVGL's refresh: REFR_START
                last_refr = t
                face = face_inv
                if face:
                    face_seen = t
                if want:
                    if fold or face:
                        last = t
                    want, fold = False, 0
                    draws.append(t)
                    folded += face
                    own += not face
                face_inv = inv = False
        return draws, own, folded

    def test_cadence_over_a_face(self):
        hz = define(read("voicechat_logic.h"), "VC_STRIP_FACE_HZ")
        self.assertEqual(hz, 60)   # the default (30: the fallback switch)
        for h, at_least in ((60, 45), (30, 28)):
            draws, own, folded = self.run_second(h)
            gaps = [b - a for a, b in zip(draws, draws[1:])]
            print(f"\nwave over a face at VC_STRIP_FACE_HZ {h}: {len(draws)} a second ({own} own, {folded} with face "
                  f"frames), gaps {min(gaps)}-{max(gaps)} ms")
            self.assertGreaterEqual(len(draws), at_least)
            self.assertGreaterEqual(len(draws), 15 * 2)   # twice or more the face's own ~15
            self.assertLessEqual(max(gaps), 1000 // h + 24)
            self.assertGreater(folded, 5)           # most face frames take the band along

    def test_late_face_frames_dont_stall_it(self):
        draws, own, folded = self.run_second(60, late=set(range(0, 20, 2)))
        gaps = [b - a for a, b in zip(draws, draws[1:])]
        self.assertGreaterEqual(len(draws), 40)
        self.assertLessEqual(max(gaps), 20 + 24 + 16)

    def test_fold_into_a_pending_face_frame(self):
        f = self.lib.vc_wave_face_step
        self.assertEqual(f(1000, 980, 950, 0, True, 60), FOLD)      # a face frame is asked for: with it
        self.assertEqual(f(1010, 980, 950, 1000, True, 60), WAIT)   # still waiting for it
        self.assertEqual(f(1010, 980, 950, 1000, False, 60), WAIT)  # (just drawn elsewhere or coming)
        self.assertEqual(f(1024, 980, 950, 1000, False, 60), NOW)   # late: on its own
        self.assertEqual(f(1000, 980, 1000 - 60, 0, False, 60), FOLD)   # due in 6 ms: not just ahead of its TE wait
        self.assertEqual(f(1000, 980, 1000 - 30, 0, False, 60), NOW)    # mid-way: its own refresh
        self.assertEqual(f(1000, 990, 1000 - 30, 0, False, 60), WAIT)   # 10 ms since the last: not yet at 60
        self.assertEqual(f(1000, 980, 1000 - 30, 0, False, 30), WAIT)   # 20 ms: not yet at 30

    def test_band_only_invalidation(self):
        lh = read("voicechat_logic.h")
        bw, bh, y, by = (define(lh, n) for n in ("VC_BAND_W", "VC_BAND_H", "VC_Y", "VC_BAND_Y"))
        n = define(lh, "VC_PILLS") + 1
        r = (ctypes.c_int * 4)()
        quiet = (ctypes.c_uint8 * n)(*([0] * n))
        self.assertTrue(self.lib.vc_strip_rect(quiet, 0.5, r))
        rows_quiet = r[3] - r[1] + 1
        self.assertLessEqual(rows_quiet, 10)                  # dots: a few rows of the 56
        self.assertTrue(r[1] <= y - by - 2 and r[3] >= y - by + 2)
        loud = (ctypes.c_uint8 * n)(*([255] * n))
        self.assertTrue(self.lib.vc_strip_rect(loud, 0.5, r))
        self.assertTrue(0 <= r[0] <= r[2] <= bw - 1 and 0 <= r[1] <= r[3] <= bh - 1)
        print(f"\nwave band: quiet {rows_quiet} rows, loud {r[3] - r[1] + 1} of {bh}")
        vc = read("voicechat.c")
        rs = body(vc, "static void render_strip_at(int64_t now, bool part)\n{")
        self.assertIn("vc_strip_rect(s_strip.hist, frac, nr)", rs)
        self.assertIn("lv_obj_invalidate_area(s_strip_img, &a);", rs)
        self.assertIn("lv_obj_get_style_translate_y(s_ov, LV_PART_MAIN) == 0", rs)
        st = body(vc, "static void strip_step(int64_t now, bool on_home)")
        self.assertIn("lv_obj_invalidate_area(s_strip_img, &a);", st)
        self.assertNotIn("lv_obj_invalidate(s_strip_img)", st)
        self.assertIn("VC_STRIP_FACE_HZ", st)
        # (5) over Messages or a still face: every tick, the whole band, as before
        self.assertIn("if (!vc_strip_face_sync(on_home, now, s_face_seen)) {", st)
        self.assertIn("render_strip_at(now, true);", st)

    def test_drawn_at_the_refresh_by_time(self):
        # the slide comes from the clock at the refresh's start, not from a frame count
        cb = body(read("voicechat.c"), "static void refr_start_cb(lv_event_t *e)\n{")
        self.assertIn("int64_t now = esp_timer_get_time() / 1000;", cb)
        self.assertIn("vc_strip_tick(&s_strip, now);", cb)
        self.assertIn("render_strip_at(now, true);", cb)
        self.assertIn("if (s_fold_ms || face) s_wave_last = now;", cb)
        self.assertNotIn("if (!sprites_face_frame_waiting()) return;", cb)   # any refresh, not face frames alone
        rs = body(read("voicechat.c"), "static void render_strip_at(int64_t now, bool part)\n{")
        self.assertIn("float frac = vc_strip_frac(&s_strip, now);", rs)

    def test_counter_line(self):
        vc = read("voicechat.c")
        lg = body(vc, "static void wave_count_log(int64_t now)")
        self.assertIn('use_log("talk: wave %.0f/s', lg)
        self.assertIn("wave_count_log(now);", body(vc, "static void tick(lv_timer_t *tm)"))
        self.assertIn("wave_count_begin(now);", body(vc, "static void rec_begin(bool from_chat, int64_t now)"))
        # the longest line it can make stays under use_log's 112
        line = "talk: wave 9999/s (99999 own, 99999 w/ face, 99999 tick; 99999 quiet, 99999 strips covered) 99.9 s"
        self.assertLess(len(line), 112)


class NoGlassWorkAndCover(unittest.TestCase):
    def test_no_capture_or_blur_in_the_wave_refresh(self):
        f = read("ui_frost.c")
        r = body(f, "static void glass_refr_cb(lv_event_t *e)")
        self.assertIn("if (!face && s && s_glass_on && !s_glass_want && hole_ok(s) && d->inv_p > 0 && d->inv_p < LV_INV_BUF_SIZE) {", r)
        self.assertIn("in = lv_area_is_in(a, &c, 0) && !(a->x1 == c.x1 && a->y1 == c.y1 && a->x2 == c.x2 && a->y2 == c.y2);", r)
        self.assertLess(r.index("s_inner = false;"), r.index("if (!s_glass_want) return;"))
        cb = body(f, "static void frost_cb(lv_event_t *e)")
        self.assertIn("bool holed = bar && (face || s_inner) && hole_ok(s);", cb)
        self.assertIn("|| holed;   // the last blur stays", cb)   # no blur
        self.assertIn("if (!holed && uf_capture(", cb)           # no capture
        self.assertIn("#include \"src/misc/lv_area_private.h\"", f)   # lv_area_is_in
        self.assertIn("#include \"src/display/lv_display_private.h\"", f)   # inv_areas, LV_INV_BUF_SIZE

    def test_the_cover(self):
        vc = read("voicechat.c")
        cc = body(vc, "static void cover_cb(lv_event_t *e)")
        self.assertIn("ui_frost_covers(info->area)", cc)
        self.assertIn("s_phase != VC_REC || s_in_chat || !s_wave_home", cc)   # never over Messages
        self.assertIn("info->res = LV_COVER_RES_COVER;", cc)
        mk = body(vc, "static void cover_make(void)")
        self.assertIn("lv_obj_create(lv_screen_active())", mk)
        self.assertIn("lv_obj_add_event_cb(s_cover, cover_cb, LV_EVENT_COVER_CHECK, NULL);", mk)
        self.assertIn("lv_obj_set_size(s_cover, VC_BAND_W, VC_BAND_H);", mk)
        self.assertIn('#include "src/core/lv_obj_event_private.h"', vc)   # lv_cover_check_info_t's fields
        self.assertIn("cover_drop();", body(vc, "static void overlay_off(void)"))
        self.assertIn("cover_drop();", body(vc, "static void release(void)\n{"))
        self.assertIn("if (!from_chat) cover_make();", body(vc, "static void rec_begin(bool from_chat, int64_t now)"))
        fc = body(read("ui_frost.c"), "bool ui_frost_covers(const lv_area_t *a)")
        self.assertIn("if (!s_inner || !s || !hole_ok(s)) return false;", fc)
        self.assertIn("bool ui_frost_covers(const lv_area_t *area);", read("ui_frost.h"))

    def test_the_band_lies_in_the_baked_glass(self):
        # the cover is only true if the bar's stored copy is drawn over every band pixel: each band row inside its
        # baked run (span), on the real 364 x 84 bar
        lh = read("voicechat_logic.h")
        vc = read("voicechat.c")
        bx, by, bw, bh = (define(lh, n) for n in ("VC_BAND_X", "VC_BAND_Y", "VC_BAND_W", "VC_BAND_H"))
        cap_w, cap_x, top = 364, 51, 354 - 84 // 2
        self.assertIn("#define VC_CAP_W     (2 * (VC_ARROW_X + VC_CAP_H / 2 - VC_MID_X))   // 364", vc)
        self.assertIn("#define VC_CAP_X     (VC_MID_X - VC_CAP_W / 2)                      // 51", vc)
        w, h = cap_w, 84
        with tempfile.TemporaryDirectory() as tmp:
            so = pathlib.Path(tmp) / "uf.so"
            subprocess.run(["cc", "-shared", "-fPIC", "-O2", "-I", str(FW), "-o", str(so), str(FW / "ui_frost_logic.c"),
                            "-lm"], check=True)
            lib = ctypes.CDLL(str(so))
            lib.uf_bytes.restype = ctypes.c_size_t
            g = (ctypes.c_uint8 * 128)()
            mem = (ctypes.c_uint8 * lib.uf_bytes(w, h))()
            pic = (ctypes.c_uint16 * (w * h))()
            span = (ctypes.c_int16 * (2 * h))()
            lib.uf_init(g, w, h, mem)
            lib.uf_set_pic(g, pic)
            lib.uf_set_span(g, span)
            rnd = random.Random(7)
            px = (ctypes.c_uint16 * (w * h))(*[rnd.randrange(65536) for _ in range(w * h)])
            look = Look(0x7BD0, 102, 14, 41, 97)
            lib.uf_capture(g, px, w, 0, 0, w - 1, h - 1)
            lib.uf_blur(g, ctypes.byref(look))
            lib.uf_composite(g, px, w, 0, 0, w - 1, h - 1, w, h, w, ctypes.byref(look))   # bakes
            for y in range(by, by + bh):
                r = y - top
                self.assertLessEqual(span[2 * r], bx - cap_x, y)
                self.assertGreaterEqual(span[2 * r + 1], bx + bw - 1 - cap_x, y)


if __name__ == "__main__":
    unittest.main()
