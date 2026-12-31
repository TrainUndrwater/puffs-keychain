"""29 Dec 2:07 PM: music started with every speaker at 0 and nothing on the glass said why it was quiet. The volume screen now
comes up by itself, once a start; at 0 the ring shows one small white speck where it begins, and no knob."""
import ctypes
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import lvgl_host as H

FW = H.FW
MUSIC = (FW / "music.c").read_text()
f = lambda h: H.func(MUSIC, h)


class Z(ctypes.Structure):
    _fields_ = [("seen", ctypes.c_bool), ("was", ctypes.c_bool), ("armed", ctypes.c_bool), ("t0", ctypes.c_int64), ("off", ctypes.c_int64)]


class When(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "ml.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "music_logic.c"), "-lm"], check=True)
        L = ctypes.CDLL(str(so))
        L.music_zero_due.restype = ctypes.c_bool
        L.music_zero_due.argtypes = [ctypes.POINTER(Z), ctypes.c_bool, ctypes.c_int, ctypes.c_int64, ctypes.c_bool]
        L.music_zero_arm.argtypes = [ctypes.POINTER(Z), ctypes.c_int64]
        cls.L = L

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_(self, *steps):   # (seconds, playing, volume, can) -> the seconds it came up at
        z, up = Z(), []
        for s in steps:
            if s[1] == "order": self.L.music_zero_arm(z, s[0] * 1000)
            elif self.L.music_zero_due(z, s[1], s[2], s[0] * 1000, s[3]): up.append(s[0])
        return up

    def test_once_a_start(self):
        self.assertEqual(self.run_((0, False, 0, True), (30, True, 0, True), (31, True, 0, True), (90, True, 0, True)), [30])
        self.assertEqual(self.run_((0, False, 9, True), (30, True, 9, True), (40, True, 0, True)), [])      # turned down later: meant
        self.assertEqual(self.run_((0, True, 0, True), (5, True, 0, True)), [])                               # already playing
        self.assertEqual(self.run_((0, False, 0, True), (30, True, 0, True), (60, False, 0, True), (63, True, 0, True)), [30])   # between songs
        self.assertEqual(self.run_((0, False, 0, True), (30, True, 0, True), (60, False, 0, True), (90, True, 0, True)), [30, 90])

    def test_waits_for_music_to_show(self):
        self.assertEqual(self.run_((0, False, 0, False), (30, True, 0, False), (50, True, 0, True)), [50])
        self.assertEqual(self.run_((0, False, 0, False), (30, True, 0, False), (151, True, 0, True)), [])     # long since
        self.assertEqual(self.run_((0, False, 0, False), (30, True, 0, False), (35, True, 7, False), (50, True, 0, True)), [])

    def test_an_order_over_music_that_played(self):
        self.assertEqual(self.run_((0, True, 0, True), (20, "order"), (21, True, 0, True), (22, True, 0, True)), [21])
        self.assertEqual(self.run_((0, True, 7, True), (20, "order"), (21, True, 7, True)), [])


RING = MUSIC[MUSIC.index("static void ring_speck("):MUSIC.index("static void ring_inval(")]
SRC = r'''
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include "lvgl.h"
#include "music_logic.h"
#define RING_KNOB 26
#define RING_TRACK_OPA 56
''' + re.search(r"#define RING_SPECK .*\n", MUSIC)[0] + r'''
static lv_obj_t *s_ring; static int s_ring_pos, s_ring_w = RING_W; static uint8_t s_ring_fade = 255; static bool s_ring_knob;
static bool ring_cache_blit(lv_layer_t *l, const lv_area_t *c) { return false; }
''' + RING + r'''
static uint16_t FB[466 * 466]; static uint8_t strip[466 * 48 * 2];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    int w = lv_area_get_width(a);
    for (int y = a->y1; y <= a->y2; y++) memcpy(FB + y * 466 + a->x1, px + (y - a->y1) * w * 2, w * 2);
    lv_display_flush_ready(d);
}
int main(void)
{
    lv_init();
    lv_display_t *d = lv_display_create(466, 466);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, strip, NULL, sizeof strip, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush);
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
    s_ring = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(s_ring); lv_obj_set_size(s_ring, 466, 466); lv_obj_set_pos(s_ring, 0, 0);
    lv_obj_add_event_cb(s_ring, ring_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    for (int k = 0; k < 4; k++) {
        s_ring_w = k & 1 ? RING_W_HELD : RING_W; s_ring_knob = k & 1; s_ring_pos = k < 2 ? 0 : 6;
        lv_obj_invalidate(s_ring); lv_refr_now(d);
        int n = 0, x0 = 999, x1 = 0, y0 = 999, y1 = 0;
        for (int y = 0; y < 466; y++) for (int x = 0; x < 466; x++) if ((FB[y * 466 + x] >> 11) >= 28) {
            n++; if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
        printf("pos %d wide %d: white %d at %d..%d %d..%d\n", s_ring_pos, s_ring_w, n, x0, x1, y0, y1);
    }
    int x, y; music_ring_point(0, &x, &y); printf("start %d %d\n", x, y);
    return 0;
}
'''


@unittest.skipUnless(H.available(), "needs LVGL's source")
class Speck(unittest.TestCase):
    def test_small_and_where_the_ring_begins(self):
        out = H.run(SRC, FW / "music_logic.c")
        sx, sy = map(int, re.search(r"start (\d+) (\d+)", out).groups())
        self.assertLess(sx, 100); self.assertGreater(sy, 370)      # bottom left
        for w in (8, 16):
            n, x0, x1, y0, y1 = map(int, re.search(rf"pos 0 wide {w}: white (\d+) at (\d+)\.\.(\d+) (\d+)\.\.(\d+)", out).groups())
            self.assertTrue(20 <= n <= 64, out)
            self.assertLessEqual(max(x1 - x0, y1 - y0), 8, out)
            self.assertLessEqual(max(abs((x0 + x1) / 2 - sx), abs((y0 + y1) / 2 - sy)), 1.5, out)
        self.assertGreater(int(re.search(r"pos 6 wide 16: white (\d+)", out)[1]), 500, out)   # the knob again above 0


class Screen(unittest.TestCase):
    def test_never_sends_a_volume(self):
        for h in ("static void zero_show(void)", "static void zero_check(void)", "static void chip_vol(void)"):
            for bad in ("send_volume", "post_job", "now.volume =", "sd_"):
                self.assertNotIn(bad, f(h), h)

    def test_ends_like_the_side_buttons(self):
        self.assertIn("lv_timer_set_period(s_btn_timer, VG_ZERO_MS);", f("static void zero_show(void)"))
        self.assertIn("lv_timer_set_period(s_btn_timer, VG_BTN_MS);", f("static void btn_show(int v)"))   # a press: its own second again
        self.assertIn("s_zero_on = false;", f("static void vg_drop(void)"))
        self.assertIn("if (v > 0 && s_zero_on) { s_zero_on = false; hide(s_vg_hint, true); }", f("static void vg_show(int v, bool held)"))

    def test_buttons_under_it_take_no_tap(self):
        d = MUSIC[MUSIC.rindex("static void drag_tick(lv_timer_t *t)"):]
        self.assertIn("s_swiped = s_zero_on;", d)
        self.assertLess(d.index("if (s_zero_on) {   // up by itself"), d.index("nav_music_sheet(0, dy, 0);"))
        self.assertLess(d.index("if (s_zero_on) { ring_width(RING_W, false); vg_hide(); }"), d.index("vp_show(true, 0);"))

    def test_only_over_now_playing(self):
        c = f("static void zero_check(void)")
        for w in ("nav_music_on_top()", "s_cur == PG_NOW", "!vp_open()", "!pick_open()", "!s_vol_held", "!s_vg_on", "!s_pend.on", "s_d->now.ok", "vol_known",
                  "app_screen_awake()", "!cam_quiet_now()", "!cam_alert_showing()", "!talk_busy()", "!live_busy()"):
            self.assertIn(w, c)
        self.assertIn("if (s_panel) zero_check();", f("void music_tick(void)"))


if __name__ == "__main__":
    unittest.main()
