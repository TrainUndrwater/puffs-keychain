"""29 Dec 1:58 PM: the colours behind Music jumped to a new song's. They fade over two seconds now, in the bands' own
memory, in few steps, a third of the screen a frame, and give way to a finger."""
import re
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import lvgl_host as H

FW = H.FW
MUSIC = (FW / "music.c").read_text()
A, Z = MUSIC.index("#define FADE_MS "), MUSIC.index("static void bands_free(void)")
STATE = MUSIC[A:Z]
FNS = "\n".join(H.func(MUSIC, h) for h in ("static void fade_tick(lv_timer_t *t)", "static void fade_to("))

SRC = r'''
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stdbool.h>
#include "lvgl.h"
#include "ui_backdrop.h"
#include "music_logic.h"
static char LINE[200]; static bool HELD; static ui_backdrop_t s_bd; static uint32_t s_fold_col;
static void use_log(const char *f, ...) { va_list a; va_start(a, f); vsnprintf(LINE, sizeof LINE, f, a); va_end(a); }
static bool fade_held(void) { return HELD; }
bool ui_layer_drain(lv_layer_t *l, const char *w) { while (l->draw_task_head) { lv_draw_dispatch_wait_for_request(); lv_draw_dispatch(); } return true; }
''' + STATE + FNS + r'''
static uint16_t FB[466 * 466], WAS[466 * 466], WANT[466 * 466];
static uint8_t strip[466 * 48 * 2];
static int PX, FR, MAXPX, TOT;
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    int w = lv_area_get_width(a);
    for (int y = a->y1; y <= a->y2; y++) memcpy(FB + y * 466 + a->x1, px + (y - a->y1) * w * 2, w * 2);
    PX += w * lv_area_get_height(a);
    lv_display_flush_ready(d);
}
static uint32_t T; static uint32_t tick(void) { return T; }
static void go(int ms) { for (int i = 0; i < ms; i += 5) { T += 5; PX = 0; lv_timer_handler(); if (PX) { FR++; TOT += PX; if (PX > MAXPX) MAXPX = PX; } } }
static int far(void)   // the biggest change of any pixel's red, of 31
{
    int m = 0;
    for (int i = 0; i < 466 * 466; i++) { int d = abs((FB[i] >> 11) - (WAS[i] >> 11)); if (d > m) m = d; }
    memcpy(WAS, FB, sizeof FB);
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
    const uint32_t a[3] = { 0x903020, 0x802840, 0x701810 }, b[3] = { 0x203890, 0x186080, 0x105048 };
    ui_backdrop_set(&s_bd, b[0], b[1], b[2], 0); go(100); memcpy(WANT, FB, sizeof FB);
    ui_backdrop_set(&s_bd, a[0], a[1], a[2], 0); go(100); memcpy(WAS, FB, sizeof FB);
    uint16_t *tile = s_bd.tile[5];
    FR = MAXPX = TOT = 0;
    fade_to(b[0], b[1], b[2]);
    int worst = 0, moved = 0;
    for (int k = 0; k < 24; k++) { go(100); int f = far(); if (f > worst) worst = f; if (f) moved++; if (!k) printf("first tenth %d\n", f); }
    printf("frames %d biggest %d screens %d worst jump %d moved %d same %d running %d tile kept %d\n%s\n", FR, MAXPX, TOT / (466 * 466),
           worst, moved, !memcmp(FB, WANT, sizeof FB), s_fd != NULL, tile == s_bd.tile[5], LINE);
    // the same song again: nothing
    FR = 0; fade_to(b[0], b[1], b[2]); go(300); printf("again: frames %d running %d\n", FR, s_fd != NULL);
    // a finger half way: a step begun is finished, then nothing until it lifts, then on to the end
    LINE[0] = 0; fade_to(a[0], a[1], a[2]); go(735); HELD = true; go(100); printf("held: partly %d\n", s_bd.partly);
    FR = 0; go(3000); printf("held: frames %d running %d\n", FR, s_fd != NULL);
    HELD = false; go(600); int mid = s_fd != NULL; go(1000); printf("after: mid %d running %d %s\n", mid, s_fd != NULL, LINE);
    // another song in the middle of one: from what shows, and on to the newest
    fade_to(b[0], b[1], b[2]); go(900); far(); fade_to(0x308030, 0x308030, 0x308030); go(100); printf("turn: jump %d\n", far());
    go(2300); printf("turn: running %d at %06x %06x\n", s_fd != NULL, (unsigned)s_bd.col[0], (unsigned)s_bd.col[2]);
    // closed in the middle of a step
    fade_to(a[0], a[1], a[2]); go(600); ui_backdrop_free(&s_bd); go(300); printf("freed: running %d\n", s_fd != NULL);
    // hardly another colour: hardly a frame
    ui_backdrop_set(&s_bd, a[0], a[1], a[2], 0); go(100); FR = 0; fade_to(a[0] + 0x020202, a[1], a[2]); go(2300); printf("near: frames %d\n", FR);
    return 0;
}
'''


@unittest.skipUnless(H.available(), "needs LVGL's source")
class Fade(unittest.TestCase):
    def test_fade(self):
        with tempfile.TemporaryDirectory() as t:
            (Path(t) / "esp_heap_caps.h").write_text("#pragma once\n#include <stdlib.h>\n#define MALLOC_CAP_SPIRAM 0\n"
                "#define heap_caps_malloc(n, c) malloc(n)\n#define heap_caps_free free\n#define heap_caps_get_free_size(c) ((size_t)4000000)\n")
            out = H.run(SRC, FW / "ui_backdrop.c", FW / "music_logic.c", f"-I{t}")
        m = re.search(r"frames (\d+) biggest (\d+) screens (\d+) worst jump (\d+) moved (\d+) same 1 running 0 tile kept 1", out)
        self.assertTrue(m, out)
        frames, big, screens, jump, moved = map(int, m.groups())
        self.assertLessEqual(screens, 20, out)              # at most ten whole screens a second
        self.assertLessEqual(big, 466 * 186, out)           # never more than the top part in one frame
        self.assertLessEqual(jump, 3, out)                  # no step you'd call a jump (it was 14 at once)
        self.assertGreaterEqual(moved, 12, out)
        self.assertRegex(out, r"faded in (19|20|21)\d\d ms")
        self.assertIn("again: frames 0 running 0", out)
        self.assertIn("held: partly 0", out)                # no edge left on the glass
        self.assertIn("held: frames 0 running 1", out)
        self.assertIn("after: mid 1 running 0 music colours", out)
        self.assertLessEqual(int(re.search(r"turn: jump (\d+)", out)[1]), 3, out)
        self.assertIn("turn: running 0 at 308030 308030", out)
        self.assertIn("freed: running 0", out)
        self.assertLessEqual(int(re.search(r"near: frames (\d+)", out)[1]), 3, out)

    def test_only_while_you_look(self):
        t = H.func(MUSIC, "static void backdrop_tint(")
        self.assertIn("if (!fresh && s_open && nav_music_on_top() && !nav_music_sliding()) {", t)
        self.assertLess(t.index("fade_to(tl, tr, bot);"), t.index("ui_backdrop_set(&s_bd"))
        self.assertIn("fade_stop();", H.func(MUSIC, "static void bands_free(void)"))
        h = H.func(MUSIC, "static bool fade_held(void)")
        for w in ("music_moving()", "nav_music_sliding()", "s_ring_held", "s_vol_held", "s_vg_on", "lv_obj_get_y(s_panel) != 0"):
            self.assertIn(w, h)


if __name__ == "__main__":
    unittest.main()
