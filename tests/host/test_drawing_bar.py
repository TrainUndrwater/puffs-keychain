"""The bar in the drawing's waiting bubble (31 Dec: an estimate of when it's done, beside the animation; the bar only,
no time left): what it goes by (draw_logic.c), and what's on the glass (draw_wait.c and nav.c's own, drawn by the firmware's LVGL)."""
import ctypes
import re
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

import lvgl_host as H

FW = H.FW
NAV, D = (FW / "nav.c").read_text(), (FW / "draw.c").read_text()


class Times(ctypes.Structure):   # draw_logic.h draw_times_t
    _fields_ = [("magic", ctypes.c_uint32), ("n", ctypes.c_uint16 * 4), ("ds", ctypes.c_uint16 * 8 * 4), ("kb", ctypes.c_uint16 * 8 * 4), ("sum", ctypes.c_uint32)]


class Bar(ctypes.Structure):
    _fields_ = [("at", ctypes.c_int16), ("dl0", ctypes.c_int16)]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "x.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Werror", f"-I{FW}", "-o", str(so), str(FW / "draw_logic.c")], check=True)
        L = cls.L = ctypes.CDLL(str(so))
        L.draw_times_ok.restype = ctypes.c_bool
        L.draw_times_need.restype = ctypes.c_long
        L.draw_times_need.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_long]
        L.draw_bar.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_long, ctypes.c_long]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def est(self, t):
        return [self.L.draw_times_est(ctypes.byref(t), k) for k in range(4)]

    def test_four_kinds_each_its_own(self):
        t = Times()
        self.assertEqual(self.est(t), [17000, 60000, 20000, 23000])
        k = lambda c, m: self.L.draw_time_kind(ctypes.c_bool(c), ctypes.c_bool(m))  # noqa: E731
        self.assertEqual([k(0, 0), k(0, 1), k(1, 0), k(1, 1)], [0, 1, 2, 3])
        for ms in (30000, 90000, 31000):
            self.L.draw_times_add(ctypes.byref(t), 3, ms, 400)
        self.assertEqual(self.est(t), [17000, 60000, 20000, 31000])   # the median, of its own kind only
        for i in range(8):
            self.L.draw_times_add(ctypes.byref(t), 3, 40000, 400)
        self.assertEqual(self.est(t)[3], 40000)                       # the last eight
        for i in range(70000):
            self.L.draw_times_add(ctypes.byref(t), 0, 12000, 100)     # the count never runs over
        self.assertEqual(self.est(t)[0], 12000)

    def test_kept_whole_or_not_at_all(self):
        t = Times()
        self.assertFalse(self.L.draw_times_ok(ctypes.byref(t)))
        self.L.draw_times_add(ctypes.byref(t), 0, 12000, 100)
        self.assertTrue(self.L.draw_times_ok(ctypes.byref(t)))
        b = bytearray(bytes(t)); b[20] ^= 1
        self.assertFalse(self.L.draw_times_ok(ctypes.byref(Times.from_buffer(b))))

    def test_what_a_picture_needs(self):
        t, KB = Times(), 1024
        n = lambda k, c: self.L.draw_times_need(ctypes.byref(t), k, c)  # noqa: E731
        self.assertEqual((n(0, 1768 * KB), n(2, 90 * KB), n(0, -1)), (140 * KB, 90 * KB, 140 * KB))   # a still's answer goes on long after its picture
        self.assertEqual((n(3, 900 * KB), n(3, -1)), (900 * KB, 0))    # a moving one's first: its length, or not known
        self.L.draw_times_add(ctypes.byref(t), 3, 23000, 300)
        self.assertEqual((n(3, 900 * KB), n(3, -1)), (300 * KB, 300 * KB))

    def test_never_back_never_full(self):
        b = Bar()
        step = lambda ms, rx=0, need=0: self.L.draw_bar(ctypes.byref(b), ms, 20000, rx, need)  # noqa: E731
        seen = [step(ms) for ms in range(0, 14000, 1000)]
        self.assertGreater(seen[-1], 700)
        seen += [step(14000 + i * 100, i * 1024, 100 * 1024) for i in range(0, 140)]   # more than it needed
        self.assertEqual(seen[-1], 970)
        seen += [step(30000), step(31000, 0, 50 * 1024), step(600000)]                  # cut off, asked again
        self.assertEqual(seen, sorted(seen))
        self.assertLess(max(seen), 1000)
        slow = Bar()                                                                    # stalled: it says so
        self.L.draw_bar(ctypes.byref(slow), 15000, 20000, 0, 0)
        a = self.L.draw_bar(ctypes.byref(slow), 16000, 20000, 10240, 102400)
        self.assertEqual(self.L.draw_bar(ctypes.byref(slow), 60000, 20000, 10240, 102400), a)

    def test_no_test_is_counted(self):
        self.assertIn("if (est && !test && !fell && !s_nokeep) times_keep(", D)
        self.assertIn("long need = atomic_load(&s_dl_seq) == d->seq ? atomic_load(&s_dl_need) : 0;", D)   # a replaced one's bytes never fill the next one's bar
        r = D[D.index("static void reveal_now(uint32_t seq)\n{"):]
        r = r[:r.index("\n}\n")]
        self.assertLess(r.index("s_first_r = full_show("), r.index("s_first_at = now_ms();"))   # timed till it's on the screen


PROG = r'''
#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "draw_wait.h"
#include "draw_wait_logic.h"
#include "draw_logic.h"
LV_FONT_DECLARE(inter_semibold_22)
#define CAMCARD_W 366
#define CAMCARD_H 274
#define CHAT_PAD_H 18
static uint32_t T; static uint32_t tick(void) { return T; }
void use_log(const char *f, ...) { va_list a; va_start(a, f); printf("log "); vprintf(f, a); va_end(a); puts(""); }
static int s_bubble_r = 28; static bool camcard_wait_seen(void) { return true; }
static lv_obj_t *label(lv_obj_t *p, const lv_font_t *f, uint32_t c, const char *t) { lv_obj_t *l = lv_label_create(p); lv_obj_set_style_text_font(l, f, 0); lv_obj_set_style_text_color(l, lv_color_hex(c), 0); lv_label_set_text(l, t); return l; }
@@CODE@@
static uint8_t strip[366 * 40 * 2]; static uint16_t g[366 * 274]; static long sent;
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { int w = lv_area_get_width(a); sent += w * lv_area_get_height(a); for (int y = a->y1; y <= a->y2; y++) memcpy(g + y * 366 + a->x1, p + (y - a->y1) * w * 2, w * 2); lv_display_flush_ready(d); }
static void show(const char *f) { FILE *o = fopen(f, "wb"); fwrite(g, 1, sizeof(g), o); fclose(o); }
int main(void)
{
    lv_init(); lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(366, 274); lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, strip, NULL, sizeof(strip), LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, flush);
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(DW_BG), 0);
    lv_obj_t *w = NULL, *l = NULL; camcard_wait_make(lv_screen_active(), "Drawing red fox", &w, &l);
    lv_obj_update_layout(w); printf("title %d %d %d\n", (int)lv_obj_get_y(l), (int)(inter_semibold_22.line_height - inter_semibold_22.base_line), (int)inter_semibold_22.line_height);
    draw_bar_t b = { 0 };
    draw_wait_progress(w, 0);
    for (int ms = 0; ms <= 20000; ms += 20) {
        T += 20;
        if (ms % 1000 == 0 && ms) draw_wait_progress(w, draw_bar(&b, ms, 17000, ms > 12000 ? (ms - 12000) * 20L : 0, ms > 12000 ? 140000 : 0));
        lv_timer_handler();
        if (ms % 100 == 0) { int n = 0; for (int x = 53; x < 313; x++) n += g[200 * 366 + x] == 0xFFFF; printf("px %d %d\n", ms, n); }
        if (ms == 10000) show("mid.bin");
        if (ms == 15000) sent = 0;
        if (ms == 16000) printf("sent %ld\n", sent);
    }
    show("end.bin");
    const char *q = "Drawing a colourful cartoon of a friendly robot chef in a red helmet kicking a ball past a goalie on a sunny field";
    lv_label_set_text(l, q); camcard_wait_fit(w, l, q); lv_refr_now(d); show("long.bin");
    draw_wait_stop(w); draw_wait_progress(w, 0); T += 20; lv_timer_handler(); lv_refr_now(d); show("again.bin");
    return 0;
}
'''


@unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
class Glass(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        t = cls.t = Path(cls.tmp.name)
        code = "#define CAMCARD_WAIT_LINES 4\n" + H.func(NAV, "static void camcard_wait_fit(") + H.func(NAV, "static void camcard_wait_make(")
        a, inc = H.lib()
        (t / "t.c").write_text(PROG.replace("@@CODE@@", code))
        (t / "sdkconfig.h").write_text("")
        r = subprocess.run(["cc", "-w", "-g", "-fsanitize=address", *inc, f"-I{H.LVGL}", f"-I{t}", f"-I{FW}", str(t / "t.c"),
                            *(str(FW / f) for f in ("draw_wait.c", "draw_wait_logic.c", "draw_logic.c", "inter_semibold_22.c")), str(a), "-lm", "-o", str(t / "t")], capture_output=True, text=True)
        if r.returncode:
            raise AssertionError(r.stderr[-5000:])
        r = subprocess.run([str(t / "t")], cwd=t, capture_output=True, text=True)
        if r.returncode:
            raise AssertionError(r.stdout[-500:] + r.stderr[-4000:])
        cls.o = r.stdout

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def px(self, f, x, y):
        return struct.unpack_from("<H", (self.t / f).read_bytes(), (y * 366 + x) * 2)[0]

    def test_where_it_is(self):
        y, up, lh = map(int, re.search(r"title (\d+) (\d+) (\d+)", self.o).groups())
        self.assertEqual(y + up, 168)                                           # the title stands on y 168
        W = 0xFFFF
        self.assertEqual((self.px("mid.bin", 53 + 6, 194), self.px("mid.bin", 53 + 6, 205), self.px("mid.bin", 53, 200)), (W, W, W))
        self.assertTrue(W not in (self.px("mid.bin", 53, 194), self.px("mid.bin", 52, 200), self.px("mid.bin", 59, 193), self.px("mid.bin", 59, 206)))   # round ends, 12 px
        bg, track = self.px("mid.bin", 316, 200), self.px("mid.bin", 306, 200)
        self.assertNotEqual(bg, track)                                          # the rest of it, faint
        disc = self.px("mid.bin", 183 + 28, 98)
        self.assertEqual({self.px("mid.bin", x, y) for x, y in ((183 - 28, 98), (183, 66), (183, 129))}, {disc})   # the pencil's disc, its middle at y 98
        for y in range(212, 262):                                               # nothing under it: tiles only
            self.assertNotIn(W, {self.px("mid.bin", x, y) for x in range(40, 326, 3)})

    def test_smooth_never_back_never_full(self):
        n = [int(x) for x in re.findall(r"^px \d+ (\d+)", self.o, re.M)]
        self.assertEqual(n, sorted(n))
        self.assertLess(max(b - a for a, b in zip(n[20:], n[21:])), 12)         # no jump
        self.assertGreater(len(set(n)), 60)
        self.assertTrue(240 <= n[-1] < 256, n[-1])                               # the bytes all here, the picture not yet
        self.assertRegex(self.o, r"log drawing wait: [\d.]+ fps .*; bar to 252 of 260 px, back 0 times")
        self.assertLess(int(re.search(r"sent (\d+)", self.o)[1]), 50 * (68 * 68 + 3 * 46 * 46) + 20000)   # a second of it: the badge and tiles, the bar a strip

    def test_four_lines_fit_and_a_new_try_starts_over(self):
        ys = [y for y in range(274) if self.px("long.bin", 60, y) == 0xFFFF and self.px("long.bin", 70, y) == 0xFFFF and self.px("long.bin", 90, y) == 0xFFFF]
        self.assertEqual(len(ys), 12)
        self.assertTrue(200 < ys[0] < 250)
        self.assertNotEqual(self.px("again.bin", 60, ys[0] + 6), 0xFFFF)


if __name__ == "__main__":
    unittest.main()
