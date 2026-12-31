"""The talking bar over a playing face, part 2 (27 Dec, "talkbar 1" on 9d837454: the face loops on time, but the
panel's TE wait "too slow" on 100% of face frames with the bar up, 55-60 -> 84-99 us a row; holding the waveform or
the blur still changed nothing). Every face frame redrew the whole 364 x 84 bar: the face under it, its capture, a
60 KB copy out of PSRAM and ~2,500 rim pixels in float. Now the rim is baked into the bar's full-size glass once per
blur (the same pixels), face frames leave the bar's middle out (its glass hides the face there whole), and the
glass gets its own refresh every 250 ms while a face plays, never inside a face frame."""
import ctypes
import pathlib
import random
import subprocess
import tempfile
import time
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"


def read(name):
    return (FW / name).read_text()


def body(src, head):
    b = src[src.index(head):]
    return b[:b.index("\n}\n")]


class Look(ctypes.Structure):
    _fields_ = [("tint", ctypes.c_uint16), ("tint_a", ctypes.c_uint8), ("blur", ctypes.c_uint8),
                ("rim_a", ctypes.c_uint8), ("rim_top_a", ctypes.c_uint8)]


LOOK = Look(0x7BD0, 102, 14, 41, 97)   # ui_frost_clear


class BakedRim(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "uf.so"
        probe = pathlib.Path(cls.tmp.name) / "probe.c"
        probe.write_text('#include "ui_frost_logic.h"\nint uf_test_baked(const uf_glass_t *g) { return g->baked; }\n')
        subprocess.run(["cc", "-shared", "-fPIC", "-O2", "-I", str(FW), "-o", str(so), str(FW / "ui_frost_logic.c"),
                        str(probe), "-lm"], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.uf_bytes.restype = ctypes.c_size_t
        cls.keep = []

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def glass(self, w, h, span):
        g = (ctypes.c_uint8 * 128)()
        mem = (ctypes.c_uint8 * self.lib.uf_bytes(w, h))()
        self.lib.uf_init(g, w, h, mem)
        pic = (ctypes.c_uint16 * (w * h))()
        self.lib.uf_set_pic(g, pic)
        self.keep += [mem, pic]
        if span:
            sp = (ctypes.c_int16 * (2 * h))()
            self.lib.uf_set_span(g, sp)
            self.keep.append(sp)
        return g

    @staticmethod
    def noise(w, h, seed):
        r = random.Random(seed)
        return (ctypes.c_uint16 * (w * h))(*[r.randrange(65536) for _ in range(w * h)])

    def comp(self, g, bg, w, h, show_w, strip=48, cols=None):
        out = (ctypes.c_uint16 * (w * h))(*bg)
        x0, x1 = cols or (0, w - 1)
        for y0 in range(0, h, strip):
            y1 = min(h, y0 + strip) - 1
            self.lib.uf_composite(g, ctypes.byref(out, (y0 * w + x0) * 2), w, x0, y0, x1, y1, w, h, show_w,
                                  ctypes.byref(LOOK))
        return out

    def test_the_same_pixels(self):
        # baked (span) and worked out per pixel (no span) draw exactly the same, strip by strip, a part of the
        # columns, the bar widening (the join) and whole again, a new blur between
        for w, h in ((364, 84), (84, 84)):
            a, b = self.glass(w, h, False), self.glass(w, h, True)
            for step, show_w in enumerate((w, w, (w + h) // 2, h, w, w)):
                if step in (0, 4):
                    under = self.noise(w, h, step)
                    for g in (a, b):
                        self.lib.uf_capture(g, under, w, 0, 0, w - 1, h - 1)
                        self.lib.uf_blur(g, ctypes.byref(LOOK))
                bg = self.noise(w, h, 10 + step)
                for strip, cols in ((48, None), (40, None), (7, None), (84, (w // 5, w - w // 3))):
                    self.assertEqual(list(self.comp(a, bg, w, h, show_w, strip, cols)),
                                     list(self.comp(b, bg, w, h, show_w, strip, cols)), (w, step, strip, cols))
                self.assertEqual(self.lib.uf_test_baked(b), int(show_w == w), (w, step))

    def test_the_middle_hides_whats_under_it(self):
        # the columns uf_hole gives, every row: the same pixels over any background (what a face frame leaves out)
        w, h = 364, 84
        x0, x1 = ctypes.c_int(), ctypes.c_int()
        self.lib.uf_hole(w, h, ctypes.byref(x0), ctypes.byref(x1))
        self.assertEqual((x0.value, x1.value), (42, 321))
        g = self.glass(w, h, True)
        self.lib.uf_capture(g, self.noise(w, h, 1), w, 0, 0, w - 1, h - 1)
        self.lib.uf_blur(g, ctypes.byref(LOOK))
        black = self.comp(g, (ctypes.c_uint16 * (w * h))(), w, h, w)
        white = self.comp(g, (ctypes.c_uint16 * (w * h))(*([0xFFFF] * (w * h))), w, h, w)
        for y in range(h):
            for x in range(x0.value, x1.value + 1):
                self.assertEqual(black[y * w + x], white[y * w + x], (x, y))
        ring = sum(black[i] != white[i] for i in range(w * h)) - sum(
            black[i] == 0 and white[i] == 0xFFFF for i in range(w * h))   # (outside the shape: the background)
        self.assertLess(ring, 400)   # only the outer anti-aliased ring still mixes (was ~2,500 per-pixel sums)

    def test_host_speed(self):
        w, h = 364, 84
        a, b = self.glass(w, h, False), self.glass(w, h, True)
        for g in (a, b):
            self.lib.uf_capture(g, self.noise(w, h, 2), w, 0, 0, w - 1, h - 1)
            self.lib.uf_blur(g, ctypes.byref(LOOK))
        out = self.noise(w, h, 3)
        t = []
        for g in (a, b):
            self.lib.uf_composite(g, out, w, 0, 0, w - 1, h - 1, w, h, w, ctypes.byref(LOOK))
            t0 = time.perf_counter()
            for i in range(50):
                self.lib.uf_composite(g, out, w, 0, 0, w - 1, h - 1, w, h, w, ctypes.byref(LOOK))
            t.append((time.perf_counter() - t0) / 50 * 1e6)
        print(f"\ntalkbar TE: the bar's composite on the host {t[0]:.0f} us per pixel rim, {t[1]:.0f} us baked")
        self.assertLess(t[1], t[0])


class Wired(unittest.TestCase):
    def test_spans_in_the_glass_area(self):
        f = read("ui_frost.c")
        self.assertIn("UI_FROST_PICS * UF_SPAN_BYTES(UI_FROST_MAX_H))", f)   # the buttons' in the area
        self.assertIn("uf_set_span(&s->g, (int16_t *)(s->bar_mem + UF_PIC_BYTES(UI_FROST_MAX_W, UI_FROST_MAX_H)));", f)
        self.assertIn("uf_set_span(g, span);", f)   # kept across a resize
        self.assertIn("s->opaque = g && g->baked;", f)

    def test_face_frames_leave_the_middle_out(self):
        s = read("sprites.c")
        inv = body(s, "static void face_inv(const lv_area_t *box)")
        self.assertIn("ui_frost_face_hole(&hole)", inv)
        self.assertIn("lv_obj_invalidate_area(s_img, &p[i]);", inv)
        self.assertIn("face_inv(&box);", body(s, "static void show_slot(int slot, bool all)"))
        cb = body(s, "static void face_refr_cb(lv_event_t *e)")
        self.assertIn("case LV_EVENT_RENDER_START:", cb)   # a face frame's areas top to bottom (the TE hold's reckoning)
        self.assertIn("d->inv_area_joined[j - 1] = f;", cb)
        f = read("ui_frost.c")
        ok = body(f, "static bool hole_ok(const slot_t *s)")
        for want in ("s->opaque", "g->baked", "!g->fresh", "lv_obj_is_visible(s->obj)", "UI_FROST_FACE_BAR_TINT_ONLY"):
            self.assertIn(want, ok)
        self.assertIn("bool ui_frost_face_hole(lv_area_t *out);", read("ui_frost.h"))

    def test_no_blur_or_capture_in_a_holed_face_frame(self):
        cb = body(read("ui_frost.c"), "static void frost_cb(lv_event_t *e)")
        self.assertIn("bool holed = bar && (face || s_inner) && hole_ok(s);", cb)   # (the waveform's own: test_talkbar_smooth)
        self.assertIn("|| holed;   // the last blur stays", cb)
        self.assertIn("if (!holed && uf_capture(g, p, (int)stride, x0, y0, x1, y1)) s->kicked = false;", cb)

    def test_the_glass_refresh(self):
        f = read("ui_frost.c")
        self.assertIn("#define UI_FROST_FACE_GLASS_MS 250", f)
        self.assertIn("#define UI_FROST_GLASS_PUT_OFF 3", f)
        self.assertIn("s_glass = lv_timer_create(glass_cb, UI_FROST_FACE_GLASS_MS, NULL);", f)
        g = body(f, "static void glass_cb(lv_timer_t *t)")
        self.assertIn("lv_timer_pause(t);", g)   # no face frames: it stops (no wake-ups on a still screen)
        r = body(f, "static void glass_refr_cb(lv_event_t *e)")
        self.assertIn("a->x2 = c.x1 + x0 - 1;", r)   # put off: the round ends stay in the face frame
        self.assertIn("s_glass_again = ++s_glass_put_off < UI_FROST_GLASS_PUT_OFF;", r)
        # its display callbacks come before voicechat's (the waveform band is asked for after it looks)
        vc = read("voicechat.c")
        self.assertLess(vc.index("s_cap = ui_frost_bar("), vc.index("refr_start_cb, LV_EVENT_REFR_START"))


if __name__ == "__main__":
    unittest.main()
