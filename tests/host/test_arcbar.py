"""The curved scroll bar (owner, 22 Dec 3:42 PM): one helper (ui_arcbar.c) for Messages, Alerts and Settings in
place of the straight bar. An arc centre 233,233, radius 226, 7 px, round ends, -25 to +25 degrees around 3 o'clock;
track white 26%, thumb solid white (black in light mode); only while scrolling, then a fade; none when it all fits;
the thumb is the visible share; never takes touches; only its strip is redrawn. Real LVGL for where it lands."""
import ctypes
import math
import pathlib
import subprocess
import tempfile
import unittest

import lvgl_host as H

FW = H.FW


class Thumb(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "ab.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "ui_arcbar_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))

    def thumb(self, top, bottom, view):
        out = (ctypes.c_int * 3)()
        ok = self.lib.arcbar_thumb(top, bottom, view, out)
        return bool(ok), out[1], out[2]

    def test_fits_means_no_bar(self):
        self.assertFalse(self.thumb(0, 0, 466)[0])

    def test_visible_share_and_ends(self):
        ok, a0, a1 = self.thumb(0, 466, 466)   # half visible, at the top
        self.assertTrue(ok)
        self.assertEqual((a0, a1), (-250, 0))
        self.assertEqual(self.thumb(466, 0, 466)[1:], (0, 250))   # at the bottom

    def test_minimum_length(self):
        ok, a0, a1 = self.thumb(50000, 50000, 466)
        self.assertEqual(a1 - a0, 80)

    def test_rubber_band_shortens_and_stays_at_the_end(self):
        _, a0, a1 = self.thumb(-100, 2000, 466)
        self.assertEqual(a0, -250)
        self.assertLess(a1 - a0, 80)
        self.assertGreaterEqual(a1 - a0, 40)

    def test_degrees(self):
        self.assertEqual([self.lib.arcbar_deg(t) for t in (-250, 0, 250, -4, 4)], [335, 0, 25, 0, 0])


SRC = r"""#include "lvgl.h"
#include "ui_arcbar.h"
#include <stdio.h>
static uint16_t fb[466 * 466];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p)
{
    int w = lv_area_get_width(a);
    for (int y = a->y1; y <= a->y2; y++)
        for (int x = a->x1; x <= a->x2; x++) fb[y * 466 + x] = ((uint16_t *)p)[(y - a->y1) * w + (x - a->x1)];
    lv_display_flush_ready(d);
}
static uint32_t ms;
static uint32_t tick(void) { return ms; }
static int lum(int x, int y) { uint16_t c = fb[y * 466 + x]; return ((c >> 11) * 255 / 31 + ((c >> 5) & 63) * 255 / 63 + (c & 31) * 255 / 31) / 3; }
static void step(int n) { for (int i = 0; i < n; i++) { ms += 10; lv_timer_handler(); } }
int main(void)
{
    lv_init();
    lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(466, 466);
    static uint8_t buf[466 * 466 * 2];
    lv_display_set_buffers(d, buf, NULL, sizeof(buf), LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(d, flush);
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
    lv_obj_t *page = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(page);
    lv_obj_set_size(page, 466, 466);
    lv_obj_t *list = lv_obj_create(page);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, 466, 466);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(list, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    for (int i = 0; i < ROWS; i++) { lv_obj_t *r = lv_obj_create(list); lv_obj_remove_style_all(r); lv_obj_set_size(r, 300, 100); }
    ui_arcbar_attach(list);
    ui_arcbar_attach(list);   // twice: still one
    if (LIGHT) { lv_obj_set_style_bg_color(lv_screen_active(), lv_color_white(), 0); ui_arcbar_set_light(list, true); }
    step(3);
    int before = lum(459, 233);
    ui_arcbar_flash(list);
    step(2);
    // the top of the track (thumb at the top: list not scrolled), the far end (track only), the middle of the strip
    double r = 226;
    int tx = 233 + (int)lround(r * cos(-20 * M_PI / 180)), ty = 233 + (int)lround(r * sin(-20 * M_PI / 180));
    int ex = 233 + (int)lround(r * cos(22 * M_PI / 180)), ey = 233 + (int)lround(r * sin(22 * M_PI / 180));
    printf("before %d thumb %d track %d inside %d outside %d\n", before, lum(tx, ty), lum(ex, ey), lum(233 + 215, 233), lum(233 + 233 - 1, 120));
    lv_indev_t *in = lv_indev_create();
    lv_obj_t *hit = lv_indev_search_obj(lv_screen_active(), &(lv_point_t){ 233 + 226, 233 });
    printf("hit list %d children %u bars_in_page %u\n", hit == list, (unsigned)lv_obj_get_child_count(list), (unsigned)lv_obj_get_child_count(page));
    step(100);   // held, then faded
    printf("after %d\n", lum(tx, ty));
    (void)in;
    lv_obj_delete(page);   // the list and its bar go together
    step(2);
    printf("deleted ok\n");
    return 0;
}
"""


@unittest.skipUnless(H.available(), "no LVGL sources")
class Drawn(unittest.TestCase):
    def run_it(self, rows, light=0):
        src = f"#define ROWS {rows}\n#define LIGHT {light}\n#include <math.h>\n" + SRC
        out = H.run(src, FW / "ui_arcbar.c", FW / "ui_arcbar_logic.c")
        return dict(line.split(" ", 1) for line in out.strip().splitlines())

    def nums(self, s):
        it = s.split()
        return {it[i]: int(it[i + 1]) for i in range(0, len(it) - 1, 2)} if len(it) % 2 == 0 else s

    def test_dark_thumb_white_track_faint_fades_never_touched(self):
        o = self.run_it(12)
        b = self.nums("before " + o["before"])
        self.assertLess(b["before"], 10)                 # nothing until it scrolls
        self.assertGreater(b["thumb"], 230)               # solid white
        self.assertTrue(40 <= b["track"] <= 100, b)       # ~26% white
        self.assertLess(b["inside"], 10)                  # 7 px: nothing well inside it
        self.assertLess(b["outside"], 10)
        h = self.nums(o["hit"])
        self.assertEqual(h["list"], 1)                    # the touch goes to the list under it
        self.assertEqual(h["children"], 12)               # no extra child in the list
        self.assertEqual(h["bars_in_page"], 2)            # the list and its one bar
        self.assertLess(int(o["after"]), 10)              # faded
        self.assertIn("deleted", o)

    def test_light_is_black(self):
        o = self.run_it(12, light=1)
        b = self.nums("before " + o["before"])
        self.assertLess(b["thumb"], 25)

    def test_fits_draws_nothing(self):
        o = self.run_it(3)
        b = self.nums("before " + o["before"])
        self.assertLess(b["thumb"], 10)
        self.assertLess(b["track"], 10)


class Wired(unittest.TestCase):
    def test_three_surfaces_and_no_straight_bar(self):
        nav, watch = (FW / "nav.c").read_text(), (FW / "watch.c").read_text()
        self.assertIn("ui_arcbar_attach(s_chat_list)", nav)
        self.assertIn("ui_arcbar_attach(s_set_scroll)", nav)
        self.assertIn("ui_arcbar_attach(s_list)", watch)
        self.assertNotIn("LV_PART_SCROLLBAR", nav)
        self.assertIn("ui_arcbar_set_light(s_chat_list, s_light)", nav)
        cm = (FW / "CMakeLists.txt").read_text()
        self.assertIn('"ui_arcbar.c"', cm)
        self.assertIn('"ui_arcbar_logic.c"', cm)


class AB(unittest.TestCase):
    def test_pass_measures_off_then_on(self):
        sp = (FW / "screen_pass.c").read_text()
        self.assertEqual(sp.count('{ "arcbar 0", 300 }'), 3)
        self.assertEqual(sp.count('{ "arcbar 1", 300 }'), 3)
        self.assertIn('"arcbar ", 7)) { ui_arcbar_enable(', (FW / "nav.c").read_text())
        self.assertIn("if (s_off) return;", (FW / "ui_arcbar.c").read_text())


class ScreenPassStack(unittest.TestCase):
    def test_room_to_build_panels(self):   # 22 Dec 4:50 PM: a stack overflow in the pass's task (4 KB) building a screen
        self.assertIn('"screen_pass", 12 * 1024', (FW / "screen_pass.c").read_text())


if __name__ == "__main__":
    unittest.main()
