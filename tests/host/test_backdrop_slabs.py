"""31 Dec: a fade of Music's backdrop ran at 20 steps a second (45 ms of drawing each: some 15 for its rows, a pixel and a row at
a time; the rest for what lies on it, drawn again with it). Now four rows are worked out at once (ui_blend_rows4), and the slabs
with much on them wait while their colours are within UI_BD_LAG of the ones they show. Real LVGL here, with Music's own slabs:
at every step the glass is the resting picture of that step's colours to one step of 5 or 6 bits, and the end is it exactly."""
import re
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import lvgl_host as H

FW = H.FW
MUSIC = (FW / "music.c").read_text()
CUT = re.search(r"static const int16_t CUT\[\] = \{[^}]*\};", MUSIC)[0]
CALL = re.search(r"ui_backdrop_slabs\(&s_bd, CUT, .*\);", MUSIC)[0]

SRC = r'''
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "lvgl.h"
#include "ui_backdrop.h"
#include "ui_blend.h"
#include "music_logic.h"
bool ui_layer_drain(lv_layer_t *l, const char *w) { while (l->draw_task_head) { lv_draw_dispatch_wait_for_request(); lv_draw_dispatch(); } return true; }
static ui_backdrop_t s_bd; static uint32_t T; static ui_bd_faded_t F;
static void done(const ui_bd_faded_t *f) { F = *f; }
static uint32_t tick(void) { return T; }
static uint16_t FB[466 * 466], WANT[466 * 466];
static uint8_t strip[466 * 40 * 2];
static int PX, STRIPS;
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    int w = lv_area_get_width(a);
    for (int y = a->y1; y <= a->y2; y++) memcpy(FB + y * 466 + a->x1, px + (y - a->y1) * w * 2, w * 2);
    PX += w * lv_area_get_height(a); STRIPS++;
    lv_display_flush_ready(d);
}
static void rest(const uint32_t c[3])   // the picture these colours have at rest: each row on its own, as the tiles hold it
{
    for (int y = 0; y < 466; y++) {
        int at = y < UI_BD_GLOW_Y ? 0 : y - (y - UI_BD_GLOW_Y) % 8 + (y - UI_BD_GLOW_Y) % 4 + 2;
        ui_blend_row(c[0], c[1], c[2], WANT + y * 466, 466, 0, 466, ui_blend_rise(at, UI_BD_H, UI_BD_GLOW_Y), y);
    }
}
static int off(void)
{
    int m = 0;
    for (int i = 0; i < 466 * 466; i++) {
        int r = abs((FB[i] >> 11) - (WANT[i] >> 11)), g = abs((FB[i] >> 5 & 63) - (WANT[i] >> 5 & 63)), b = abs((FB[i] & 31) - (WANT[i] & 31));
        m = LV_MAX(m, LV_MAX(r, LV_MAX(g, b)));
    }
    return m;
}
int main(void)
{
    lv_init(); lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(466, 466);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, strip, NULL, sizeof strip, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush);
    lv_obj_t *box = ui_backdrop_create(&s_bd, lv_screen_active(), 466);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_HIDDEN);
    CUTS
    CALLS
    static const uint32_t C[][2][3] = {
        { { 0x903020, 0x802840, 0x701810 }, { 0x203890, 0x186080, 0x105048 } },   // about as far as covers go (65 %)
        { { 0x484038, 0x505860, 0x283038 }, { 0x604838, 0x384858, 0x403020 } },   // an ordinary pair
        { { 0x303030, 0x303030, 0x202020 }, { 0x343434, 0x303030, 0x202020 } },   // hardly any change
        { { 0xF8F8F8, 0x101010, 0xFFFFFF }, { 0x000000, 0xFFFFFF, 0x000000 } },   // too light for the four at once
    };
    for (int n = 0; n < 4; n++) {
        ui_backdrop_set(&s_bd, C[n][0][0], C[n][0][1], C[n][0][2], 0);
        for (int i = 0; i < 50; i++) { T++; lv_timer_handler(); }
        rest(C[n][0]); int first = off(), worst = 0, mid = 0, light = 0, heavy = 0, most = 0;
        uint32_t t0 = T;
        ui_backdrop_fade(&s_bd, C[n][1], 2000, NULL, done);
        while (s_bd.fade) {
            PX = STRIPS = 0;
            lv_timer_handler();
            if (!PX) { T++; continue; }
            rest(s_bd.col);
            int o = off();
            if (o > worst) worst = o;
            if (T - t0 > 900 && T - t0 < 1100 && o > mid) mid = o;
            if (PX == 466 * 466) heavy++; else light++;
            if (STRIPS > most) most = STRIPS;
            T += PX == 466 * 466 ? 40 : 21;   // Puffs' time for one with everything, and without the busy slabs (31 Dec, worked out)
        }
        PX = 0;
        for (int i = 0; i < 50; i++) { T++; lv_timer_handler(); }
        rest(C[n][1]);
        printf("pair %d: start %d middle %d worst %d end %d | %d ms, %d steps, %d whole, %d light, strips %d, fps %d\n", n, first, mid, worst,
               memcmp(FB, WANT, sizeof FB) != 0, F.ms, F.frames, F.whole, light, most, F.busy ? (F.frames - 1) * 1000 / F.busy : 0);
    }
    return 0;
}
'''


@unittest.skipUnless(H.available(), "needs LVGL's source")
class Slabs(unittest.TestCase):
    def test_every_step_is_the_picture_of_its_colours(self):
        with tempfile.TemporaryDirectory() as t:
            (Path(t) / "esp_heap_caps.h").write_text("#pragma once\n#include <stdlib.h>\n#define MALLOC_CAP_SPIRAM 0\n"
                "#define heap_caps_malloc(n, c) malloc(n)\n#define heap_caps_free free\n#define heap_caps_get_free_size(c) ((size_t)4000000)\n")
            out = H.run(SRC.replace("CUTS", CUT).replace("CALLS", CALL), FW / "ui_backdrop.c", FW / "music_logic.c", f"-I{t}")
        rows = [tuple(map(int, m)) for m in re.findall(r"pair \d: start (\d+) middle (\d+) worst (\d+) end (\d+) \| (\d+) ms, (\d+) steps, (\d+) whole, "
                                                       r"(\d+) light, strips (\d+), fps (\d+)", out)]
        self.assertEqual(len(rows), 4, out)
        for n, (start, mid, worst, end, ms, steps, whole, light, strips, fps) in enumerate(rows):
            self.assertEqual((start, end), (0, 0), out)      # both ends: exactly the resting picture
            self.assertLessEqual(max(mid, worst), 2 if n == 3 else 1, out)   # and every step of the way, the slabs that wait too (black to white, which no cover gives: 2)
            self.assertTrue(2000 <= ms <= 2045, out)
            self.assertLessEqual(strips, 13, out)
        self.assertGreater(rows[0][7], 10, out)              # some steps without the busy slabs even with colours far apart
        self.assertGreater(rows[1][7], rows[1][6], out)      # most of them for an ordinary pair
        self.assertGreaterEqual(rows[0][9], 28, out)
        self.assertGreaterEqual(rows[1][9], 33, out)

    def test_slabs_fit_the_page(self):
        cut = list(map(int, re.findall(r"\d+", CUT.split("{")[1])))
        self.assertEqual(cut[0], 0)
        self.assertTrue(all(c % 2 == 0 for c in cut) and cut == sorted(set(cut)) and len(cut) <= 16)
        n = {k: int(v) for k, v in re.findall(r"#define (NP_\w+)\s+(\d+)", (FW / "music_logic.h").read_text())}
        busy = sum(1 << int(k) for k in re.findall(r"1 << (\d+)", CALL))
        slab = lambda y: max(i for i, c in enumerate(cut) if c <= y)
        for y in (48, n["NP_TITLE_Y"], n["NP_SUB_Y"], n["NP_CTRL_Y"] - n["NP_PLAY_D"] // 2, n["NP_CTRL_Y"] + n["NP_PLAY_D"] // 2 - 1):
            self.assertTrue(busy >> slab(y) & 1, y)
        self.assertFalse(busy >> slab(n["NP_ART_Y"]) & 1)


if __name__ == "__main__":
    unittest.main()
