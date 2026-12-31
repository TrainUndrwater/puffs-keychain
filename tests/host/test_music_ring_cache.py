"""Music's volume ring from a cached picture (26 Dec): page swipes ran 22 fps with the ring and 27.4 fps without it
(bench), because every swiped frame measured both arcs over their whole 444 px box. The arcs are now measured once
(ring_cache_build) and mixed in from that (ring_cache_blit). Real LVGL here: the cached ring must be the live ring's
pixels exactly, over a noisy picture, at every fade toward Speakers; made again when the volume moves; never used
or made while a finger holds the ring; and the cover background it was benched against is gone."""
import random
import re
import unittest
from pathlib import Path

import lvgl_host as H

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
MUSIC = (FW / "music.c").read_text()


def block():   # the ring's drawing, from its opacity to the end of ring_draw_cb
    i = MUSIC.index("#define RING_TRACK_OPA")
    return MUSIC[i:MUSIC.index("\n}\n", MUSIC.index("static void ring_draw_cb(lv_event_t *e)")) + 3]


def fn(head):
    return H.func(MUSIC, head)


SRC = r"""#include "lvgl.h"
#include "src/core/lv_obj_event_private.h"
#include "src/core/lv_obj_private.h"
#include "src/draw/sw/lv_draw_sw_mask_private.h"
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"
#include "music_logic.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CONFIG_PUFFS_MUSIC_BENCH 1
#define MALLOC_CAP_SPIRAM 0
#define heap_caps_malloc(n, c) malloc(n)
#define heap_caps_free(p) free(p)
static int64_t esp_timer_get_time(void) { return 1000000000LL; }
#define use_log(...) (printf("log " __VA_ARGS__), printf("\n"))
#define ESP_LOGW(tag, ...) printf("warn\n")
#define ESP_LOGD(tag, ...) ((void)0)
#define TAG "t"
#define gp_spring_running(x) 0
static bool ui_layer_drain(lv_layer_t *layer, const char *who) { (void)layer; (void)who; return true; }   /* ui_drain.h (27 Dec): drawn at once on the host */
static float s_off;
static bool g_moving = true;
static bool music_moving(void) { return g_moving; }
static lv_obj_t *s_ring;
static uint8_t s_ring_fade = 255;
static int s_ring_pos = -1, s_ring_w = RING_W;
static bool s_ring_knob, s_ring_held;
static int g_arcs;   // live arcs asked of LVGL
#define lv_draw_arc(l, d) (g_arcs++, lv_draw_arc(l, d))
BLOCK
#undef lv_draw_arc
static uint16_t fb[466 * 466], ref[466 * 466];
static uint16_t bg[466 * 466];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p)
{
    int w = lv_area_get_width(a);
    for (int y = a->y1; y <= a->y2; y++)
        for (int x = a->x1; x <= a->x2; x++) fb[y * 466 + x] = ((uint16_t *)p)[(y - a->y1) * w + (x - a->x1)];
    lv_display_flush_ready(d);
}
static uint32_t ms;
static uint32_t tick(void) { return ms; }
static void frame(void) { lv_obj_invalidate(lv_screen_active()); lv_refr_now(NULL); }
static int diff(void) { int n = 0; for (int i = 0; i < 466 * 466; i++) n += fb[i] != ref[i]; return n; }
static int lit(void) { int n = 0; for (int i = 0; i < 466 * 466; i++) n += fb[i] != bg[i]; return n; }
// the ring live, then cached; prints the pixels that differ and whether each way really ran
static void both(const char *name)
{
    s_bench_ring_live = true; g_arcs = 0; frame();
    int live_arcs = g_arcs, ring_px = lit();
    memcpy(ref, fb, sizeof(fb));
    s_bench_ring_live = false; g_arcs = 0; frame();
    printf("%s diff %d live_arcs %d cached_arcs %d made %d ring_px %d\n", name, diff(), live_arcs, g_arcs, s_rc_pos, ring_px);
}
int main(void)
{
    lv_init();
    lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(466, 466);
    static uint8_t buf[466 * 46 * 2];   // in strips of rows, as on Puffs
    lv_display_set_buffers(d, buf, NULL, sizeof(buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush);
    srand(7);
    for (int i = 0; i < 466 * 466; i++) bg[i] = (uint16_t)(rand() & 0xFFFF);
    for (int i = 0; i < 466; i++) bg[i * 466 + 233] = 0xFFFF;   // some white under it too
    static lv_image_dsc_t dsc;
    dsc.header.magic = LV_IMAGE_HEADER_MAGIC; dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    dsc.header.w = 466; dsc.header.h = 466; dsc.header.stride = 466 * 2;
    dsc.data_size = sizeof(bg); dsc.data = (const uint8_t *)bg;
    lv_obj_t *im = lv_image_create(lv_screen_active());
    lv_image_set_src(im, &dsc);
    lv_obj_set_pos(im, 0, 0);
    s_ring = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(s_ring);
    lv_obj_set_size(s_ring, 466, 466);
    lv_obj_set_pos(s_ring, 0, 0);
    lv_obj_add_event_cb(s_ring, ring_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    int pos[] = { 0, 1, 2, 37, 50, 99, 100 };
    int fades[] = { 255, 254, 253, 252, 200, 128, 47, 5, 3, 2, 1 };
    char n[64];
    for (unsigned i = 0; i < sizeof(pos) / sizeof(pos[0]); i++)
        for (unsigned k = 0; k < sizeof(fades) / sizeof(fades[0]); k++) {
            s_ring_pos = pos[i]; s_ring_fade = (uint8_t)fades[k];
            snprintf(n, sizeof(n), "p%d_f%d", pos[i], fades[k]);
            both(n);
        }
    // a volume change: made again for the new travel
    s_ring_fade = 255; s_ring_pos = 37; both("before");
    s_ring_pos = 64; both("changed");
    // at rest and stale: drawn live, nothing made; music_tick's warm makes it
    s_ring_pos = 20; g_moving = false; g_arcs = 0; s_bench_ring_live = false; frame();
    printf("rest_stale arcs %d made %d\n", g_arcs, s_rc_pos);
    ring_cache_warm();
    g_arcs = 0; frame();
    printf("rest_warm arcs %d made %d\n", g_arcs, s_rc_pos);
    g_moving = true;
    // a finger on the ring: live, and nothing cached
    ring_cache_free();
    s_ring_held = true; s_ring_pos = 70; both("held");
    ring_cache_warm();
    printf("held_warm made %d\n", s_rc_pos);
    s_ring_held = false; s_ring_knob = true; both("knob");
    s_ring_knob = false; s_ring_w = RING_W_HELD; both("thick");
    s_ring_w = RING_W;
    // a narrow redraw (one stretch): live
    s_ring_pos = 70; both("again");
    lv_area_t a = { 400, 100, 440, 140 };
    g_arcs = 0; lv_obj_invalidate_area(s_ring, &a); lv_refr_now(NULL);
    printf("narrow arcs %d\n", g_arcs);
    return 0;
}
"""


@unittest.skipUnless(H.available(), "no LVGL sources")
class CachedIsLive(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        out = H.run(SRC.replace("BLOCK", block()), FW / "music_logic.c")
        cls.out = out
        cls.rows = {}
        for line in out.strip().splitlines():
            if line.startswith("log ") or line == "warn":
                continue
            name, *rest = line.split()
            cls.rows[name] = {rest[i]: int(rest[i + 1]) for i in range(0, len(rest), 2)}

    def test_every_travel_and_fade_pixel_for_pixel(self):
        swept = [k for k in self.rows if k.startswith("p")]
        self.assertEqual(len(swept), 7 * 11)
        for k in swept:
            r = self.rows[k]
            self.assertEqual(r["diff"], 0, (k, r))
            self.assertEqual(r["cached_arcs"], 0, (k, r))    # really from the cache
            p, f = (int(x[1:]) for x in k.split("_"))
            self.assertEqual(r["made"], p, k)
            if f >= 128:
                self.assertGreater(r["ring_px"], 5000, k)     # the ring really drawn (the track at least)
            if f > 2:
                self.assertGreater(r["live_arcs"], 0, k)
        self.assertNotIn("warn", self.out.splitlines())      # never "not made"

    def test_made_again_when_the_volume_moves(self):
        self.assertEqual(self.rows["before"]["made"], 37)
        c = self.rows["changed"]
        self.assertEqual((c["made"], c["diff"], c["cached_arcs"]), (64, 0, 0))

    def test_at_rest_stale_is_live_till_music_tick_makes_it(self):
        self.assertEqual(self.rows["rest_stale"]["made"], 64)   # still the old one: nothing made at rest
        self.assertGreater(self.rows["rest_stale"]["arcs"], 0)
        self.assertEqual(self.rows["rest_warm"], {"arcs": 0, "made": 20})

    def test_never_while_held(self):
        h = self.rows["held"]
        self.assertEqual(h["made"], -2)          # nothing cached
        self.assertGreater(h["cached_arcs"], 0)  # drawn live both times
        self.assertEqual(h["diff"], 0)
        self.assertEqual(self.rows["held_warm"]["made"], -2)
        for k in ("knob", "thick"):
            self.assertGreater(self.rows[k]["cached_arcs"], 0, k)
            self.assertEqual(self.rows[k]["made"], -2, k)

    def test_narrow_redraw_is_live(self):
        self.assertGreater(self.rows["narrow"]["arcs"], 0)


class InTheFirmware(unittest.TestCase):
    def test_fade_applied_while_copying(self):
        b = fn("static bool ring_cache_blit(")
        self.assertIn("uint8_t ot = RING_TRACK_OPA * s_ring_fade / 255, ov = s_ring_pos > 0 ? s_ring_fade : 0;", b)
        self.assertIn("music_ring_mix(d, t, t + r[k].n, r[k].n, ot, ov);", b)
        r = fn("static void strip_apply(")
        self.assertIn("if (s_ring) lv_obj_invalidate(s_ring);", r)   # a new fade redraws it

    def test_redrawn_on_a_volume_change(self):
        self.assertIn("static bool ring_cache_fresh(void) { return s_rc_px && s_rc_pos == s_ring_pos; }", MUSIC)
        b = fn("static bool ring_cache_blit(")
        self.assertIn("if (!ring_cache_fresh() && !ring_cache_build()) return false;", b)
        self.assertIn("s_rc_moved = esp_timer_get_time();", fn("static void ring_set("))
        t = MUSIC[MUSIC.index("void music_tick(void)"):]
        self.assertIn("if (s_panel && s_open && nav_still()) ring_cache_warm();", t)   # the Speakers sheet moving too (31 Dec)
        self.assertLess(t.index("if (s_panel && s_open && (music_moving() || nav_music_sliding() || nav_sheet_busy())) return;"), t.index("ring_cache_warm();"))

    def test_nothing_cached_while_held(self):
        for head in ("static bool ring_cache_build(", "static void ring_cache_warm(", "static bool ring_cache_blit("):
            self.assertRegex(fn(head), r"if \(.*s_ring_held \|\| s_ring_knob \|\| s_ring_w != RING_W", head)

    def test_small_in_psram_freed_on_close(self):
        b = fn("static bool ring_cache_build(")
        self.assertEqual(b.count("MALLOC_CAP_SPIRAM"), 2)
        self.assertNotIn("MALLOC_CAP_INTERNAL", b)
        self.assertNotIn("466 * 466", b)
        self.assertIn("ring_cache_free();", fn("void music_hidden(void)"))
        self.assertIn("#define RC_RUNS   2", MUSIC)

    def test_the_draw_uses_it_first(self):
        d = fn("static void ring_draw_cb(lv_event_t *e)")
        self.assertLess(d.index("if (ring_cache_blit(layer, &c)) return;"), d.index("lv_draw_arc(layer, &d);"))


class CoverBackgroundGone(unittest.TestCase):   # the album-art background was dropped (26 Dec)
    def test_no_cover_background_left(self):
        for f in ("music.c", "music.h", "music_logic.c", "music_logic.h", "perf.c", "main.c", "Kconfig.projbuild"):
            s = (FW / f).read_text()
            for gone in ("cbg_", "CBG_", "coverbg", "COVERBG", "COVER_BG", "music_coverbg"):
                self.assertNotIn(gone, s, (f, gone))
        self.assertFalse((ROOT / "tests" / "host" / "test_music_coverbg.py").exists())

    def test_gradient_kept(self):
        t = fn("static void backdrop_tint(")
        self.assertIn("ui_backdrop_set(&s_bd, tl, tr, bot, 0)", t)
        self.assertIn("music_region_avg(px, n, 0, n / 2, 0, n / 2, BACK_PCT)", fn("static void cover_cols("))
        self.assertIn("s_bd_box = ui_backdrop_create(&s_bd, panel, PAGE_W);", fn("void music_build("))


if __name__ == "__main__":
    unittest.main()
