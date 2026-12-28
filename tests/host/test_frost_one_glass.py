"""One glass on the talking bar (27 Dec, photo on de8f9f7, no face behind the bar): the waveform's band was a hard-edged
darker box inside the lighter glass and a dark square sat behind the round Stop. A refresh of part of the bar (the band,
Stop's square) blurred, so that part showed a new glass and the rest the old one. Now a shape blurs only in a refresh
that redraws all of it; a part due a blur asks for the whole shape next refresh. frost_cb's steps are run here with the
glass's own sums (ui_frost_logic.c): along the band's edges and Stop's corners the glass differs from its neighbours by
at most 2 levels, with no face, over a face, during the join, over Messages, and right after the bar's copy is freed."""
import ctypes
import pathlib
import random
import subprocess
import tempfile
import unittest

from test_ui_frost import FW, defines, read


class Look(ctypes.Structure):
    _fields_ = [("tint", ctypes.c_uint16), ("tint_a", ctypes.c_uint8), ("blur", ctypes.c_uint8),
                ("rim_a", ctypes.c_uint8), ("rim_top_a", ctypes.c_uint8)]


LOOK = Look(0x7BD0, 102, 14, 41, 97)


class Bar:
    """The bar's slot as ui_frost.c keeps it: its glass, pic + span (the bar's own block), gen / shown_gen, want_whole."""

    def __init__(self, lib, w, h, new_rule=True):
        self.lib, self.w, self.h, self.new = lib, w, h, new_rule
        self.g = (ctypes.c_uint8 * 160)()
        self.mem = (ctypes.c_uint8 * lib.uf_bytes(w, h))()
        lib.uf_init(self.g, w, h, self.mem)
        self.take()
        self.gen = self.shown = 0
        self.want_whole = False
        self.screen = (ctypes.c_uint16 * (w * h))()   # what the panel shows of the bar's box

    def take(self):   # bar_pic_take
        self.pic = (ctypes.c_uint16 * (self.w * self.h))()
        self.span = (ctypes.c_int16 * (2 * self.h))()
        self.lib.uf_set_span(self.g, self.span)
        self.lib.uf_set_pic(self.g, self.pic)
        if not self.lib.uf_pic_refill(self.g):
            pass   # never blurred: the first-sight blur fills it

    def drop(self):   # bar_pic_drop (call-room, while hidden)
        self.lib.uf_set_pic(self.g, None)
        self.lib.uf_set_span(self.g, None)

    def refresh(self, under, area=None, show_w=None, covered=False, strip=12):
        """One LVGL refresh of box area (x0, y0, x1, y1; None: all of it) over under (the screen below the bar)."""
        w, h, lib = self.w, self.h, self.lib
        x0, y0, x1, y1 = area or (0, 0, w - 1, h - 1)
        whole = (x0, y0, x1, y1) == (0, 0, w - 1, h - 1)
        buf = (ctypes.c_uint16 * (w * h))(*self.screen)
        rnd = random.Random(7)
        for y in range(y0, y1 + 1):   # what's under, drawn first (the band's cover: not drawn, the buffer's leftovers)
            for x in range(x0, x1 + 1):
                buf[y * w + x] = rnd.randrange(65536) if covered else under[y * w + x]
        first = True
        for sy in range(y0, y1 + 1, strip):
            sy1 = min(y1, sy + strip - 1)
            p = ctypes.byref(buf, (sy * w + x0) * 2)
            fresh = bool(lib.uf_test_fresh(self.g))
            stale = bool(lib.uf_test_stale(self.g))
            if first and stale and not fresh:
                if lib.uf_may_blur(whole or not self.new):
                    lib.uf_blur(self.g, ctypes.byref(LOOK))
                    self.gen += 1
                else:
                    self.want_whole = True
            if not covered:
                lib.uf_capture(self.g, p, w, x0, sy, x1, sy1)
            if first and fresh:
                lib.uf_blur(self.g, ctypes.byref(LOOK))
                self.gen += 1
            first = False
            lib.uf_composite(self.g, p, w, x0, sy, x1, sy1, w, h, show_w or w, ctypes.byref(LOOK))
        if whole:
            self.shown = self.gen
        elif self.shown != self.gen:
            self.want_whole = True
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                self.screen[y * w + x] = buf[y * w + x]

    def ready(self, under, show_w=None):   # REFR_READY: the whole shape in the next refresh when asked
        if self.want_whole:
            self.want_whole = False
            self.refresh(under, show_w=show_w)

    def covers(self):   # ui_frost_covers / hole_ok: the stored glass is the one on screen
        return self.shown == self.gen and not self.lib.uf_test_fresh(self.g)


class OneGlass(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "uf.so"
        probe = pathlib.Path(cls.tmp.name) / "probe.c"
        probe.write_text('#include "ui_frost_logic.h"\nint uf_test_fresh(const uf_glass_t *g) { return g->fresh; }\n'
                         'int uf_test_stale(const uf_glass_t *g) { return g->stale; }\n')
        subprocess.run(["cc", "-shared", "-fPIC", "-O2", "-I", str(FW), "-o", str(so), str(FW / "ui_frost_logic.c"),
                        str(probe), "-lm"], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.uf_bytes.restype = ctypes.c_size_t
        cls.lib.uf_capture.restype = ctypes.c_bool
        cls.lib.uf_may_blur.restype = ctypes.c_bool
        cls.lib.uf_may_blur.argtypes = [ctypes.c_bool]
        cls.lib.uf_pic_refill.restype = ctypes.c_bool
        d = defines("VC_CAP_X", "VC_CAP_TOP", "VC_CAP_W", "VC_CAP_H", "VC_BAND_X", "VC_BAND_Y", "VC_BAND_W",
                    "VC_BAND_H", "VC_ARROW_X", "VC_STOP_D", "VC_Y")
        cls.w, cls.h = int(d["VC_CAP_W"]), int(d["VC_CAP_H"])
        bx, by = int(d["VC_BAND_X"] - d["VC_CAP_X"]), int(d["VC_BAND_Y"] - d["VC_CAP_TOP"])
        cls.band = (bx, by, bx + int(d["VC_BAND_W"]) - 1, by + int(d["VC_BAND_H"]) - 1)
        r = int(d["VC_STOP_D"]) // 2
        sx, sy = int(d["VC_ARROW_X"] - d["VC_CAP_X"]), int(d["VC_Y"] - d["VC_CAP_TOP"])
        cls.stop = (sx - r, max(0, sy - r), sx + r - 1, min(cls.h - 1, sy + r - 1))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def face(self, seed):
        w, h = self.w, self.h
        px = (ctypes.c_uint16 * (w * h))()
        for y in range(h):
            for x in range(w):
                px[y * w + x] = 0xFFFF if ((x + seed * 7) // 9 + y // 13) % 2 else 0xC618
        return px

    def black(self):
        return (ctypes.c_uint16 * (self.w * self.h))()

    def seams(self, bar, rect, show_w=None):
        """The worst step (RGB565 levels) across rect's edges, inside the glass (clear of the rim)."""
        w, h, s = self.w, self.h, bar.screen
        x0, y0, x1, y1 = rect
        lo = (w - (show_w or w)) + h // 2 + 4   # (the round ends' rim and the join's edge left out)
        hi = w - h // 2 - 4
        pairs = []
        for y in range(max(y0, 6), min(y1, h - 7) + 1):
            for xa, xb in ((x0 - 1, x0), (x1, x1 + 1)):
                if lo <= xa and xb <= hi:
                    pairs.append((y * w + xa, y * w + xb))
        for x in range(max(x0, lo), min(x1, hi) + 1):
            for ya, yb in ((y0 - 1, y0), (y1, y1 + 1)):
                if 6 <= ya and yb <= h - 7:
                    pairs.append((ya * w + x, yb * w + x))
        worst = 0
        for a, b in pairs:
            for sh, m in ((11, 31), (5, 63), (0, 31)):
                worst = max(worst, abs((s[a] >> sh & m) - (s[b] >> sh & m)))
        return worst

    def check(self, bar, show_w=None, limit=2):
        self.assertLessEqual(self.seams(bar, self.band, show_w), limit, "the band's edges")
        self.assertLessEqual(self.seams(bar, self.stop, show_w), limit, "Stop's corners")

    def settled(self, under, new_rule=True):
        bar = Bar(self.lib, self.w, self.h, new_rule)
        bar.refresh(under)
        bar.refresh(under)   # the settle redraw
        return bar

    def test_no_face_behind_the_bar(self):
        # the face goes (blank home) under the bar; then only the waveform's band and Stop's square redraw
        bar = self.settled(self.face(1))
        under = self.black()
        for n in range(4):
            bar.refresh(under, self.band)
            self.check(bar)
            bar.refresh(under, self.stop)
            self.check(bar)
            bar.ready(under)
            self.check(bar)
        self.assertTrue(bar.covers())
        # the old rule (a blur in any refresh) drew the photo's box: this test sees it
        old = self.settled(self.face(1), new_rule=False)
        old.refresh(under, self.band)   # (captured here, blurred at the next)
        old.refresh(under, self.band)
        self.assertGreater(self.seams(old, self.band), 4)
        old.refresh(under, self.stop)
        self.assertGreater(self.seams(old, self.stop), 4)

    def test_over_a_playing_face(self):
        bar = self.settled(self.face(1))
        for i in range(2, 6):   # face frames leave the middle out; the band's own refreshes are covered
            self.assertTrue(bar.covers())
            bar.refresh(self.face(i), self.band, covered=True)
            self.check(bar)
            bar.refresh(self.face(i), (0, 0, self.h // 2 - 1, self.h - 1))   # a round end, in a face frame
            bar.ready(self.face(i))
            self.check(bar)
            bar.refresh(self.face(i))   # its own glass refresh (glass_cb)
            self.check(bar)

    def test_the_fold_and_join(self):
        bar = Bar(self.lib, self.w, self.h)
        under = self.face(1)
        for sw in range(self.h, self.w + 1, 35):
            bar.refresh(under, show_w=sw)
            under = self.face(sw)
            bar.refresh(under, self.band, show_w=sw)
            self.check(bar, show_w=sw)
            bar.ready(under, show_w=sw)
            self.check(bar, show_w=sw)

    def test_over_messages(self):
        bar = self.settled(self.face(1))
        for i in range(2, 6):   # a bubble scrolls under part of the bar; then the band
            msg = self.face(10 * i)
            bar.refresh(msg, (0, 0, self.w - 1, 30 + 5 * i))
            bar.refresh(msg, self.band)
            self.check(bar)
            bar.ready(msg)
            self.check(bar)

    def test_after_the_copy_is_freed_and_made_again(self):
        bar = self.settled(self.face(1))
        bar.drop()   # call-room gives the bar's copy back while it's hidden
        under = self.black()
        bar.refresh(under, self.band)   # stretched per strip from the last blur meanwhile
        self.check(bar)
        bar.take()   # taken again: filled from the last blur, not a new one in the band
        bar.refresh(under, self.band)
        self.check(bar)
        bar.refresh(under, self.stop)
        self.check(bar)
        bar.ready(under)
        self.check(bar)

    def test_the_firmware_follows_the_rule(self):
        f = read("ui_frost.c")
        cb = f[f.index("static void frost_cb"):]
        cb = cb[:cb.index("\n}\n")]
        self.assertIn("if (uf_may_blur(s->whole)) {", cb)
        self.assertIn("s->want_whole = true;", cb)
        self.assertIn("if (s->whole) s->shown_gen = s->gen;", cb)
        self.assertIn("else if (s->shown_gen != s->gen) s->want_whole = true;", cb)
        self.assertEqual(cb.count("s->gen++;"), 2)
        self.assertIn("s->shown_gen == s->gen", f[f.index("static bool hole_ok"):])   # no cover from another glass
        r = f[f.index("static void glass_refr_cb"):]
        r = r[:r.index("\n}\n")]
        self.assertIn("if (q->obj && q->want_whole) lv_obj_invalidate(q->obj);", r)
        self.assertIn("lv_area_is_in(&c, &d->inv_areas[j], 0)", r)
        self.assertIn("s->whole = false;   // (its middle isn't in this one)", r)
        self.assertIn("if (!uf_pic_refill(&s->g)) s->g.fresh = true;", f)
        self.assertIn('#include "src/misc/lv_area_private.h"', f)
        self.assertIn('#include "src/display/lv_display_private.h"', f)


if __name__ == "__main__":
    unittest.main()
