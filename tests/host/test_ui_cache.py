"""perf/30fps (13 Dec): row pictures (firmware/main/ui_cache.c). A settled chat bubble or
card is drawn once, kept as runs, and replayed. Here: the runs hold exactly the pixels they
were made from, replaying them mixes exactly as LVGL 9.4 does (lv_color_16_16_mix), nothing
outside the asked window is touched, and a line never outgrows its buffer. Plus the wiring:
the three lists are registered, and replaying is a draw task of ui_cache.c's own draw unit, so
LVGL's draw thread never draws the same pixels at the same time (19 Dec; doubled text 16 Dec)."""
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MAIN = ROOT / "firmware/main"

C = r"""
#include <stdio.h>
#include <stdlib.h>
#define PUFFS_BLEND_HOST_TEST
#include "ui_cache_logic.h"
static uint16_t ref_mix(uint16_t c1, uint16_t c2, uint8_t mix)
{
    if(mix == 255) return c1;
    if(mix == 0) return c2;
    if(c1 == c2) return c1;
    mix = (uint32_t)((uint32_t)mix + 4) >> 3;
    uint32_t bg = (uint32_t)(c2 | ((uint32_t)c2 << 16)) & 0x7E0F81F;
    uint32_t fg = (uint32_t)(c1 | ((uint32_t)c1 << 16)) & 0x7E0F81F;
    uint32_t result = ((((fg - bg) * mix) >> 5) + bg) & 0x7E0F81F;
    return (uint16_t)(result >> 16) | result;
}
static uint32_t rnd_s = 777;
static uint32_t rnd(void) { rnd_s = rnd_s * 1664525u + 1013904223u; return rnd_s >> 8; }
int main(void)
{
    enum { W = 300 };
    static uint16_t col[W], out[UC_LINE_WORDS(W) + 4], dc[W], dst[W + 2], ref[W + 2];
    static uint8_t al[W], da[W];
    size_t most = 0;
    for (int round = 0; round < 60000; round++) {
        int w = 1 + rnd() % W, x = 0, mode = round % 5;
        while (x < w) {   // stretches: nothing, flat solid, flat see-through, letters (solid mixed colours), edges
            int n = 1 + rnd() % (mode == 4 ? 3 : 40), kind = rnd() % 5;
            uint16_t c = (uint16_t)rnd();
            uint8_t a = (uint8_t)(1 + rnd() % 254);
            for (int i = 0; i < n && x < w; i++, x++) {
                if (kind == 0) { col[x] = (uint16_t)rnd(); al[x] = 0; }
                else if (kind == 1) { col[x] = c; al[x] = 255; }
                else if (kind == 2) { col[x] = c; al[x] = a; }
                else if (kind == 3) { col[x] = (uint16_t)rnd(); al[x] = 255; }
                else { col[x] = (uint16_t)rnd(); al[x] = (uint8_t)rnd(); }
            }
        }
        out[UC_LINE_WORDS(w)] = 0xBEEF;
        size_t used = uc_encode_line(col, al, w, out);
        if (used > UC_LINE_WORDS(w) || out[UC_LINE_WORDS(w)] != 0xBEEF) { printf("line too long: %zu for %d\n", used, w); return 1; }
        if (used * 1000 / (size_t)w > most) most = used * 1000 / (size_t)w;
        uc_decode_line(out, dc, da, w);
        for (int i = 0; i < w; i++) if (da[i] != al[i] || (al[i] && dc[i] != col[i])) { printf("decode differs: round %d x %d\n", round, i); return 1; }
        // replay any window a..b: LVGL's mix inside, untouched outside
        int a = rnd() % w, b = a + rnd() % (w - a);
        dst[0] = ref[0] = 0x1234;
        for (int i = 0; i <= b - a + 1; i++) dst[1 + i] = ref[1 + i] = (uint16_t)rnd();
        for (int i = a; i <= b; i++) ref[1 + i - a] = ref_mix(col[i], ref[1 + i - a], al[i]);
        uc_draw_line(out, dst + 1, a, b);
        if (memcmp(dst, ref, (size_t)(b - a + 3) * 2)) { printf("draw differs: round %d (w %d, %d..%d)\n", round, w, a, b); return 1; }
    }
    // a bubble-like line is small: 300 flat pixels in 4 words
    for (int i = 0; i < W; i++) { col[i] = 0x39C7; al[i] = 255; }
    if (uc_encode_line(col, al, W, out) != 4) { printf("flat line not 4 words\n"); return 1; }
    printf("ok\n");
    return 0;
}
"""


class UiCache(unittest.TestCase):
    def test_runs_replay_as_lvgl_mixes(self):
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "t.c").write_text(C)
            exe = str(Path(d) / "t")
            subprocess.run(["cc", "-O2", "-Wall", "-Werror", "-fsanitize=address,undefined", "-I", str(MAIN), "-I", str(MAIN / "lvfast"),
                            str(Path(d) / "t.c"), "-o", exe], check=True)
            r = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_lists_registered(self):
        self.assertNotIn("ui_cache_list(", (MAIN / "nav.c").read_text())   # Messages: no faster with them (30 Dec, 21.2 fps with, 21.6 without)
        self.assertIn("ui_cache_list(s_list)", (MAIN / "speaker_tiles.c").read_text())
        self.assertIn("ui_cache_list(s_list)", (MAIN / "watch.c").read_text())
        self.assertIn("ui_cache_list(l)", (MAIN / "music.c").read_text())
        self.assertIn('"ui_cache.c"', (MAIN / "CMakeLists.txt").read_text())

    def test_replay_is_a_draw_task_and_psram_only(self):
        # 16 Dec: the replay wrote into the strip from the LVGL task while the draw thread drew it
        # (doubled bubble text). Now the strip replay is a draw task LVGL orders like any other.
        src = (MAIN / "ui_cache.c").read_text()
        cb = src[src.index("static void draw_cb(lv_event_t *e)"):]
        cb = cb[:cb.index("\n}\n")]
        fast = cb[:cb.index("// any other layer")]
        self.assertIn("lv_draw_add_task(layer, &pa, LV_DRAW_TASK_TYPE_IMAGE)", fast)
        self.assertIn("lv_draw_finalize_task_creation(layer, t);", fast)
        self.assertNotIn("draw_buf->data", fast)          # never writes the strip itself
        self.assertNotIn("lv_draw_dispatch", fast)        # never drives LVGL's dispatcher from inside a draw
        self.assertIn("LV_COLOR_FORMAT_PROPRIETARY_START", src)   # LVGL's software unit refuses the task
        run = src[src.index("static void uc_run(lv_draw_task_t *t)"):]
        run = run[:run.index("\n}\n")]
        # no write outside the task: clipped to the picture, the task's clip and the strip
        self.assertIn("lv_area_intersect(&c, &d->image_area, &t->clip_area)", run)
        self.assertIn("lv_area_intersect(&c, &c, &layer->buf_area)", run)
        disp = src[src.index("static int32_t uc_unit_dispatch("):]
        disp = disp[:disp.index("\n}\n")]
        self.assertIn("lv_draw_get_next_available_task(layer, t, (uint8_t)u->idx)", disp)   # only tasks free to go
        self.assertIn("LV_DRAW_TASK_STATE_FINISHED", disp)
        self.assertIn("lv_draw_dispatch_request();", disp)
        k = (MAIN / "Kconfig.projbuild").read_text()
        opt = k[k.index("config PUFFS_ROW_PICTURES"):]
        self.assertNotIn("depends on LV_OS_NONE", opt[:opt.index("help")])
        self.assertNotIn("malloc(", src.replace("heap_caps_malloc(", "").replace("heap_caps_realloc(", ""))
        self.assertEqual(src.count("MALLOC_CAP_INTERNAL"), 2)   # only read: how much is free, for the yield rule
        self.assertIn("EXT_RAM_BSS_ATTR uc_row_t s_row", src)   # the table itself is in PSRAM too
        self.assertIn("UC_FLOOR", src)



class FarRowsNotBlocked(unittest.TestCase):
    """13 Dec: one row that can't be pictured (a title with a marquee, a bare label) was picked
    as the nearest off-screen row, failed, and stopped every other off-screen row from being
    pictured ahead of the scroll (alerts, Music Recent and Speakers scrolled at 40-50 ms)."""
    SRC = (Path(__file__).resolve().parents[2] / "firmware/main/ui_cache.c").read_text()

    def test_unpicturable_row_is_passed_over(self):
        self.assertIn("if (d < best_d && row_sig(find_host(row), false, &fsig)) { best_d = d; best = row; }", self.SRC)

    def test_it_no_longer_stops_the_rest(self):
        self.assertNotIn("else s_full = true;", self.SRC)


class WhyNot(unittest.TestCase):
    """The measurement build can say, per row on screen, pictured or why not (serial 'rowwhy')."""
    SRC = (Path(__file__).resolve().parents[2] / "firmware/main/ui_cache.c").read_text()

    def test_every_refusal_in_the_signature_names_its_reason(self):
        i = self.SRC.index("static bool sig_obj("); j = self.SRC.index("// ---------------------------------------------------------------- pictures")
        body = self.SRC[i:j]
        self.assertEqual(body.count("return false;"), 2)   # the two that only pass a child's refusal up
        self.assertGreaterEqual(body.count("return NO("), 9)

    def test_only_in_the_measurement_build(self):
        i = self.SRC.index("void ui_cache_why(void)")
        self.assertIn("#if CONFIG_PUFFS_PERF_SERIAL", self.SRC[i - 200:i])


class YieldsToAsks(unittest.TestCase):
    """13 Dec, beta build in real use (voice asks on battery): black chat backdrop, slow replies,
    a restart. The pictures are given back while an ask is in flight or memory is short."""
    SRC = (Path(__file__).resolve().parents[2] / "firmware/main/ui_cache.c").read_text()

    def test_rule(self):
        import subprocess, tempfile
        d = tempfile.mkdtemp()
        (Path(d) / "t.c").write_text("#include <stdio.h>\n#define PUFFS_BLEND_HOST_TEST\n#include \"ui_cache_logic.h\"\n"
            "int main(void){printf(\"%d%d%d%d\", uc_must_yield(true, 2000000, 60000), uc_must_yield(false, 2000000, 60000),"
            "uc_must_yield(false, 200000, 60000), uc_must_yield(false, 2000000, 20000));"
            "int64_t s = 0; printf(\" %d%d%d%d\", uc_talk_begins(true, 5000, &s), uc_talk_begins(true, 7999, &s), uc_talk_begins(true, 8000, &s), uc_talk_begins(false, 9000, &s) || s);return 0;}")
        subprocess.check_call(["cc", "-I", str(MAIN), "-I", str(MAIN / "lvfast"), "-o", str(Path(d) / "t"), str(Path(d) / "t.c")])
        self.assertEqual(subprocess.check_output([str(Path(d) / "t")]).decode(), "1011 1100")   # given back as a talk begins, made again 3 s in

    def test_the_check_obeys_it(self):
        self.assertIn("bool yield = uc_must_yield(uc_talk_begins(s_talk, now, &talk_since), ps_free, int_free), off = yield;", self.SRC)
        self.assertIn("if (off || !list_on(r->list)) { drop(r, true); continue; }", self.SRC)   # every picture goes back
        self.assertIn("    if (off) return;\n    // 2. rows that have settled", self.SRC)   # and none is made
        self.assertIn('"giving the pictures back (a talk)"', self.SRC)   # with the memory figures, in the log


class OffUnlessAsked(unittest.TestCase):
    """13 Dec: in real use (streamed replies, voice asks) the beta build showed overlapping
    bubbles, a black backdrop and a restart; none of that was in our runs. Until a run with real
    streamed replies has passed, the pictures are off: plain LVGL drawing, unless a build asks."""
    def test_switch(self):
        k = (Path(__file__).resolve().parents[2] / "firmware/main/Kconfig.projbuild").read_text()
        i = k.index("config PUFFS_ROW_PICTURES")
        self.assertIn("default n", k[i:i + 400])
        src = (Path(__file__).resolve().parents[2] / "firmware/main/ui_cache.c").read_text()
        self.assertIn("#if CONFIG_PUFFS_ROW_PICTURES\nstatic bool s_off;\n#else\nstatic bool s_off = true;", src)
        self.assertNotIn("PUFFS_ROW_PICTURES", (Path(__file__).resolve().parents[2] / "firmware/sdkconfig.defaults").read_text())
        self.assertIn("CONFIG_PUFFS_ROW_PICTURES=y", (Path(__file__).resolve().parents[2] / "firmware/config/perf-row-pictures.cfg").read_text())

REAL = r"""
#include "lvgl.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define EXT_RAM_BSS_ATTR
#define ESP_LOGI(...) ((void)0)
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_INTERNAL 2
#define heap_caps_malloc(n, c) malloc(n)
#define heap_caps_realloc(p, n, c) realloc(p, n)
#define heap_caps_free free
static size_t PS = 1300 * 1024; static int64_t US = 1000000; static bool TALK;
static size_t heap_caps_get_free_size(int c) { return c == 1 ? PS : 60 * 1024; }
#define heap_caps_get_largest_free_block(c) heap_caps_get_free_size(c)
#define heap_caps_get_minimum_free_size(c) heap_caps_get_free_size(c)
static int64_t esp_timer_get_time(void) { return US; }
bool talk_busy(void) { return TALK; }
bool ui_layer_drain(lv_layer_t *l, const char *w) { while (l->draw_task_head) { lv_draw_dispatch_wait_for_request(); lv_draw_dispatch(); } return true; }
@SRC@
static uint16_t FB[466 * 466], REF[466 * 466];
static void shown(lv_display_t *d, const lv_area_t *a, uint8_t *p) { int w = lv_area_get_width(a); for (int y = a->y1; y <= a->y2; y++, p += w * 2) memcpy(FB + y * 466 + a->x1, p, w * 2); lv_display_flush_ready(d); }
static void go(int ms) { for (int k = 0; k < ms; k += 20) { US += 20000; lv_tick_inc(20); lv_timer_handler(); } }
static lv_obj_t *L, *LB[16];
static int pics(void) { int n = 0; for (int i = 0; i < UC_ROWS; i++) n += s_row[i].row != NULL; return n; }
static void whole(void) { lv_obj_invalidate(lv_screen_active()); lv_refr_now(NULL); }
/* the same frame drawn from its pictures and by LVGL itself */
static int differ(void) { whole(); memcpy(REF, FB, sizeof FB); bool was = s_list_on[0]; ui_cache_only(L, false); check(false); assert(!pics()); whole(); int n = 0, big = 0; for (int i = 0; i < 466 * 466; i++) n += FB[i] != REF[i]; for (int y = 0; y < 466; y++) big += !uc_same_line(FB + y * 466, REF + y * 466, 466); ui_cache_only(L, was); return big || n > 40 ? n + 1 : 0; }   /* (a rounding step where a tail's edge meets its bubble's) */
int main(void)
{
    lv_init(); lv_display_t *d = lv_display_create(466, 466); static uint8_t buf[466 * 48 * 2]; lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, shown);
    lv_obj_t *s = lv_screen_active(); lv_obj_set_style_bg_color(s, lv_color_hex(0x302050), 0); lv_obj_set_style_bg_grad_color(s, lv_color_hex(0x9060C0), 0); lv_obj_set_style_bg_grad_dir(s, LV_GRAD_DIR_VER, 0);
    L = lv_obj_create(s); lv_obj_remove_style_all(L); lv_obj_set_size(L, 466, 440); lv_obj_set_flex_flow(L, LV_FLEX_FLOW_COLUMN);
    for (int i = 0; i < 16; i++) {
        lv_obj_t *r = lv_obj_create(L); lv_obj_remove_style_all(r); lv_obj_set_size(r, 466, LV_SIZE_CONTENT); lv_obj_set_style_pad_ver(r, 5, 0); lv_obj_add_flag(r, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        lv_obj_t *t = lv_obj_create(r), *b = lv_obj_create(r); lv_obj_remove_style_all(t); lv_obj_remove_style_all(b); lv_obj_set_size(t, 24, 24); lv_obj_set_style_radius(t, 8, 0); lv_obj_set_style_bg_opa(t, 255, 0); lv_obj_set_style_bg_color(t, lv_color_hex(i & 1 ? 0x2060FF : 0xFFFFFF), 0); lv_obj_align(t, i & 1 ? LV_ALIGN_BOTTOM_RIGHT : LV_ALIGN_BOTTOM_LEFT, i & 1 ? -20 : 20, 0);
        lv_obj_set_size(b, 330, LV_SIZE_CONTENT); lv_obj_set_style_pad_all(b, 16, 0); lv_obj_set_style_radius(b, 26, 0); lv_obj_set_style_bg_opa(b, 255, 0); lv_obj_set_style_bg_color(b, lv_color_hex(i & 1 ? 0x2060FF : 0xFFFFFF), 0); lv_obj_align(b, i & 1 ? LV_ALIGN_TOP_RIGHT : LV_ALIGN_TOP_LEFT, i & 1 ? -30 : 30, 0);
        LB[i] = lv_label_create(b); lv_obj_set_width(LB[i], 298); lv_obj_set_style_text_font(LB[i], &lv_font_montserrat_22, 0); lv_obj_set_style_text_color(LB[i], lv_color_hex(i & 1 ? 0xFFFFFF : 0x101010), 0); lv_label_set_text_fmt(LB[i], "Made-up message %d, with words enough for three lines or so", i);
    }
    ui_cache_list(L); go(3000); assert(!pics());                                       /* off, as built */
    ui_cache_only(L, true); go(6000); int most = pics(); assert(most >= 12); assert(!s_inexact);
    for (int y = 0; y < 700; y += 97) { lv_obj_scroll_to_y(L, y, LV_ANIM_OFF); int n = differ(); if (n) { printf("%d px differ at %d", n, y); return 0; } go(3000); assert(pics() > 5); }
    lv_obj_scroll_to_y(L, 0, LV_ANIM_OFF); go(3000); uint32_t made = s_made; go(2000); assert(s_made == made);              /* at rest: made once */
    int k = pics(); lv_label_set_text(LB[1], "Other words now"); lv_refr_now(NULL); assert(pics() == k - 1); assert(!differ());   /* new words: never the old picture */
    go(4000); made = s_made; ui_cache_only(L, false); go(200); ui_cache_only(L, true); for (int y = 0; y < 60; y++) { lv_obj_scroll_to_y(L, y * 9, LV_ANIM_OFF); go(20); } assert(s_made <= made + 1);   /* none made while it moves */
    go(6000); assert(pics() > 5); TALK = true; go(200); assert(!pics()); go(2600); assert(!pics()); go(5000); assert(pics() >= 5 && s_bytes <= UC_BUDGET_TALK); assert(!differ());   /* a talk begins: all back; later, fewer */
    go(4000); assert(pics()); PS = 390 * 1024; go(400); assert(!pics()); PS = 580 * 1024; go(3000); assert(!pics());                        /* memory short: none */
    printf("ok, %d", most); return 0;
}
"""


class RealLvgl(unittest.TestCase):
    """29 Dec: the pictures again, for Messages in a talk. LVGL itself draws the same list both ways, at many places of a scroll."""
    def test_the_same_picture_and_when_they_are_made(self):
        import lvgl_host as H
        if not H.available():
            self.skipTest("no LVGL here")
        src = "\n".join(x for x in (MAIN / "ui_cache.c").read_text().splitlines()
                        if not (x.startswith("#include") and any(k in x for k in ("esp_", "sdkconfig", "ui_drain"))))
        self.assertTrue(H.run(REAL.replace("@SRC@", src), "-I" + str(MAIN / "lvfast"), "-DPUFFS_BLEND_HOST_TEST").startswith("ok"))


if __name__ == "__main__":
    unittest.main()
