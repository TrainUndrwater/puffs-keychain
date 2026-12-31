"""31 Dec: the colours behind Music fade to a new song's in two seconds, the whole screen a step every frame, also under a
finger; only a still picture standing in for Music makes it wait. Its two ends are the resting pictures."""
import re
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import lvgl_host as H

FW = H.FW
MUSIC = (FW / "music.c").read_text()
PARTS = (MUSIC[MUSIC.index("#define FADE_MS "):MUSIC.index("static void bands_free(void)")]
         + "\n".join(H.func(MUSIC, h) for h in ("static void fade_done(", "static void fade_to(")))

SRC = r'''
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdatomic.h>
#include "lvgl.h"
#include "ui_backdrop.h"
#include "music_logic.h"
static char LINE[200]; static bool COVERED; static ui_backdrop_t s_bd; static uint32_t T; static atomic_int s_song_at;
static void use_log(const char *f, ...) { va_list a; va_start(a, f); vsnprintf(LINE, sizeof LINE, f, a); va_end(a); }
static bool fade_covered(void) { return COVERED; }
static int64_t now_ms(void) { return T; }
bool ui_layer_drain(lv_layer_t *l, const char *w) { while (l->draw_task_head) { lv_draw_dispatch_wait_for_request(); lv_draw_dispatch(); } return true; }
''' + PARTS + r'''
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
static uint32_t tick(void) { return T; }
static int COST;   // a frame's drawing, ms
static int WHOLE, PART, MOVED, STILL, WORST;
static void go(int ms)
{
    for (uint32_t end = T + ms; T < end; T += 1) {
        PX = 0;
        lv_timer_handler();
        if (!PX) continue;
        FR++;
        if (PX == 466 * 466) WHOLE++; else PART++;
        int m = 0;
        for (int i = 0; i < 466 * 466; i++) { int d = abs((FB[i] >> 11) - (WAS[i] >> 11)); if (d > m) m = d; }
        // the whole screen of one moment: exactly the picture these colours have at rest
        if (memcmp(FB, WAS, sizeof FB)) MOVED++; else STILL++;
        if (m > WORST) WORST = m;
        memcpy(WAS, FB, sizeof FB);
        T += COST;
    }
}
static void zero(void) { FR = WHOLE = PART = MOVED = STILL = WORST = 0; LINE[0] = 0; }
static uint16_t A[466 * 466], M[466 * 466];
static int off(const uint16_t *a, const uint16_t *b)   // the furthest any pixel's red, green or blue is from the other's, in their own steps
{
    int m = 0;
    for (int i = 0; i < 466 * 466; i++) {
        int r = abs((a[i] >> 11) - (b[i] >> 11)), g = abs((a[i] >> 5 & 63) - (b[i] >> 5 & 63)), l = abs((a[i] & 31) - (b[i] & 31));
        if (r > m) m = r; if (g > m) m = g; if (l > m) m = l;
    }
    return m;
}
int main(void)
{
    lv_init(); lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(466, 466);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, strip, NULL, 466 * 40 * 2, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush);
    lv_obj_t *box = ui_backdrop_create(&s_bd, lv_screen_active(), 466);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_HIDDEN);
    const uint32_t a[3] = { 0x903020, 0x802840, 0x701810 }, b[3] = { 0x203890, 0x186080, 0x105048 };
    ui_backdrop_set(&s_bd, b[0], b[1], b[2], 0); go(100); memcpy(WANT, FB, sizeof FB);
    ui_backdrop_set(&s_bd, a[0], a[1], a[2], 0); go(100); memcpy(A, FB, sizeof FB);
    // the rows worked out in the strip are the tiles' own pixels to a step of the dither, a narrow piece too
    s_bd.live = true; lv_obj_invalidate(box); go(50); printf("live off %d\n", off(FB, A));
    memset(FB, 0, sizeof FB); lv_area_t n = { 101, 177, 260, 330 }; lv_obj_invalidate_area(box, &n); go(50);
    int bad = 0;
    for (int y = 178; y < 330; y++) for (int x = 102; x < 260; x++) bad += abs((FB[y * 466 + x] >> 5 & 63) - (A[y * 466 + x] >> 5 & 63)) > 1;
    printf("narrow bad %d\n", bad);
    s_bd.live = false; lv_obj_invalidate(box); go(50);
    for (int k = 0; k < 2; k++) {
        COST = k ? 28 : 0;
        ui_backdrop_set(&s_bd, a[0], a[1], a[2], 0); go(100);
        uint16_t *tile = s_bd.tile[5];
        zero(); atomic_store(&s_song_at, T - 480); uint32_t t0 = T, mid = 0;
        fade_to(b[0], b[1], b[2]);
        go(1000); memcpy(M, FB, sizeof FB); uint32_t mc[3]; memcpy(mc, s_bd.col, sizeof mc); mid = s_bd.live;
        while (s_bd.fade) go(1);
        int took = T - t0; go(60);
        printf("fade %d: took %d frames %d whole %d part %d moved %d still %d worst %d end %d tile %d live %d,%d | %s\n", COST, took, FR, WHOLE,
               PART, MOVED, STILL, WORST, !memcmp(FB, WANT, sizeof FB), tile == s_bd.tile[5], (int)mid, s_bd.live, LINE);
        lv_obj_invalidate(box); go(60); printf("tiles are the end %d\n", !memcmp(FB, WANT, sizeof FB));
        ui_backdrop_set(&s_bd, mc[0], mc[1], mc[2], 0); go(60); printf("half way off %d\n", off(FB, M));
    }
    COST = 0;
    ui_backdrop_set(&s_bd, b[0], b[1], b[2], 0); go(100);
    zero(); fade_to(b[0], b[1], b[2]); go(300); printf("again: frames %d running %d\n", FR, s_bd.fade != NULL);
    // a still picture stands in for it: nothing drawn, then on from there
    fade_to(a[0], a[1], a[2]); go(700); COVERED = true; go(60); zero(); go(1000); printf("covered: frames %d running %d\n", FR, s_bd.fade != NULL);
    COVERED = false; go(600); int on = s_bd.fade != NULL; go(800); printf("after: on %d running %d worst %d end %d | %s\n", on, s_bd.fade != NULL, WORST, !memcmp(FB, A, sizeof FB), LINE);
    // something opaque over it (a sheet): its own drawing isn't asked for again and again
    lv_obj_t *over = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(over); lv_obj_set_size(over, 466, 466);
    lv_obj_set_style_bg_opa(over, LV_OPA_COVER, 0); go(60);
    zero(); fade_to(b[0], b[1], b[2]); go(2200); printf("under a sheet: frames %d running %d\n", FR, s_bd.fade != NULL);
    lv_obj_delete(over); go(60); printf("shown again: end %d\n", !memcmp(FB, WANT, sizeof FB));
    // another song in the middle of one: from what shows
    fade_to(a[0], a[1], a[2]); go(900); zero(); fade_to(0x308030, 0x308030, 0x308030); go(2300);
    printf("turn: worst %d running %d at %06x %06x\n", WORST, s_bd.fade != NULL, (unsigned)s_bd.col[0], (unsigned)s_bd.col[2]);
    // set, or closed, in the middle
    fade_to(a[0], a[1], a[2]); go(600); ui_backdrop_set(&s_bd, b[0], b[1], b[2], 0); go(300);
    printf("set: running %d end %d\n", s_bd.fade != NULL, !memcmp(FB, WANT, sizeof FB));
    fade_to(a[0], a[1], a[2]); go(600); ui_backdrop_free(&s_bd); go(300); printf("freed: running %d\n", s_bd.fade != NULL);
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
        self.assertRegex(out, r"live off [01]\nnarrow bad 0")
        for cost, least in ((0, 90), (28, 60)):   # drawn at once: the refresh's own 50 a second; 28 ms a frame: every frame
            m = re.search(rf"fade {cost}: took (\d+) frames (\d+) whole (\d+) part (\d+) moved (\d+) still (\d+) worst (\d+) "
                          r"end 1 tile 1 live 1,0 \| (.*)", out)
            self.assertTrue(m, out)
            took, frames, whole, part, moved, still, worst = map(int, m.groups()[:7])
            self.assertTrue(1990 <= took <= 2060, out)
            self.assertEqual(part, 0, out)               # never a piece of the screen on its own
            self.assertGreaterEqual(moved, least, out)   # a step every frame
            self.assertLessEqual(still, 1, out)
            self.assertLessEqual(worst, 2, out)
            self.assertRegex(m[8], r"^music colours: faded in 20[0-5]\d ms, (\d+) steps \(\1 whole\), \d+ fps, slowest \d+ ms, held 0 ms, began 480 ms after the song$")
            fps = int(re.search(r"(\d+) fps", m[8])[1])
            self.assertTrue(45 <= fps <= 52 if not cost else 30 <= fps <= 36, out)
        self.assertEqual(out.count("tiles are the end 1"), 2, out)
        self.assertEqual(len(re.findall(r"half way off [01]\n", out)), 2, out)
        self.assertIn("again: frames 0 running 0", out)
        self.assertIn("covered: frames 0 running 1", out)
        self.assertRegex(out, r"after: on 1 running 0 worst [012] end 1 \| music colours: .* held 1\d\d\d ms")
        self.assertLessEqual(int(re.search(r"under a sheet: frames (\d+) running 0", out)[1]), 3, out)
        self.assertIn("shown again: end 1", out)
        self.assertRegex(out, r"turn: worst [012] running 0 at 308030 308030")
        self.assertIn("set: running 0 end 1", out)
        self.assertIn("freed: running 0", out)

    def test_only_while_you_look(self):
        t = H.func(MUSIC, "static void backdrop_tint(")
        self.assertIn("if (!fresh && s_open && nav_music_on_top() && !nav_music_sliding()) {", t)
        self.assertLess(t.index("fade_to(tl, tr, bot);"), t.index("ui_backdrop_set(&s_bd"))

    def test_a_finger_holds_nothing(self):
        h = H.func(MUSIC, "static bool fade_covered(void)")
        for w in ("music_moving()", "s_finger_down", "s_ring_held", "s_vol_held"):
            self.assertNotIn(w, h)
        t = H.func(MUSIC, "void music_tick(void)")   # and the song's cover, which the colours come from, comes in under one
        self.assertLess(t.index("take_song_pic();"), t.index("if (s_panel && s_open && (music_moving() || "))


if __name__ == "__main__":
    unittest.main()
