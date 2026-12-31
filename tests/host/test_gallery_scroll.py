"""Scrolling the Gallery's grid (29 Dec). gallery.c's own grid, tiles,
window and scroll callbacks in real LVGL with a real finger: only the grid under the title is redrawn, no log and no heap
walk on a scroll step, the worker is woken only when a row changes, the callbacks never read or wait for a picture, a
tile that shows up empty is counted, and the rows held stay within their limit. GALLERY_SRC=<file> runs another gallery.c."""
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

import lvgl_host as H

G = Path(os.environ.get("GALLERY_SRC") or H.FW / "gallery.c").read_text()
LOGIC = Path(os.environ.get("GALLERY_LOGIC") or H.FW)
NEW = "static void window_set(bool force)" in G


def cut(a, b):
    i = G.index(a)
    return G[i:G.index(b, i)]


PROG = r'''
#include "lvgl.h"
#include "misc/cache/instance/lv_image_cache.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "gallery_logic.h"
#include "ui_status.h"
#define EXT_RAM_BSS_ATTR
#define portMAX_DELAY 0
#define heap_caps_free free
typedef void *SemaphoreHandle_t; typedef void *TaskHandle_t;
LV_FONT_DECLARE(inter_semibold_26) LV_FONT_DECLARE(inter_regular_22)
typedef struct { uint32_t id; bool anim; } gitem_t;
static uint32_t T; static uint32_t tick(void) { return T; }
static long long esp_timer_get_time(void) { return T * 1000LL; }
static int logs, notes, wakes; static bool call, drawing;
static void use_log(const char *f, ...) { logs++; va_list a; va_start(a, f); printf("log "); vprintf(f, a); va_end(a); puts(""); }
static void mem_note(const char *w) { notes++; }
static void xTaskNotifyGive(TaskHandle_t t) { wakes++; }
static bool live_busy(void) { return call; }
static bool draw_busy(void) { return drawing; }
static void bsp_display_lock(int t) {} static void bsp_display_unlock(void) {}
static SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (void *)1; }
static void ui_meas_scroll(lv_obj_t *o, const char *n) {}
static bool item_anim(uint32_t id) { return false; } static void camplay_anim_badge(lv_obj_t *t, int a, int b) {}
static void tile_cb(lv_event_t *e) {}
static void early_drop(void) {} static void gallery_menu_drop(void) {} static void out_final(const char *w) {} static void slide_stop(void) {} static void give_end(void) {}
#include "press_force.h"
void press_force_arm(lv_obj_t *o, const press_kind_t *k) {} static const press_kind_t TILE_PUSH;
static void view_call_room(void) {}   // (the open drawing's: tests/host/test_gallery_talk.py)
static bool s_sample; static uint32_t gallery_call_drawing(void) { return 0; } static bool gallery_drawing_up(void) { return false; }
static uint16_t *s_full; static uint32_t s_full_id; static lv_image_dsc_t s_fdsc;
static void gallery_talk_mine(uint32_t id, const uint16_t *t, int s) {} static void gallery_talk_begin(uint32_t id, bool o, bool m) {}
static void lock(void) {} static void unlock(void) {}
static SemaphoreHandle_t s_mu; static TaskHandle_t s_task = (void *)1; static volatile bool s_on = true;
static gitem_t s_items[GALLERY_MAX]; static int s_n;
static lv_obj_t *s_panel, *s_title, *s_foot, *s_grid, *s_empty, *s_view, *s_tile[GALLERY_MAX];
static uint16_t *s_thumb[GALLERY_MAX]; static lv_image_dsc_t s_tdsc[GALLERY_MAX]; static uint32_t s_tile_id[GALLERY_MAX];
static int s_tiles, s_cur = -1, s_w0, s_w1 = -1, s_reads, s_read_us;
@@CODE@@
static int held(void) { int n = 0; for (int i = 0; i < s_tiles; i++) n += s_thumb[i] != NULL; return n; }
static void read_one(int i) {   // what the worker does for a tile
    uint16_t *p = malloc(GALLERY_THUMB_BYTES);
    for (int k = 0; k < 155 * 155; k++) p[k] = (uint16_t)((k % 155) * 7 + (k / 155) * 211 + i * 9973);
    bind_thumb(i, p);
}
static void read_all_wanted(void) { for (int i = s_w0; i <= s_w1; i++) if (!s_thumb[i]) read_one(i); }
static uint8_t strip[466 * 40 * 2]; static uint16_t glass[466 * 466]; static long sent; static int above;
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) {
    int w = lv_area_get_width(a);
    for (int y = a->y1; y <= a->y2; y++) memcpy(glass + y * 466 + a->x1, p + (y - a->y1) * w * 2, w * 2);
    sent += lv_area_get_size(a); if (a->y1 < GALLERY_TITLE_Y + GALLERY_TITLE_H) above++;
    lv_display_flush_ready(d);
}
static lv_point_t F; static bool down; static lv_indev_t *in; static int frames; static double cpu;
static void rd(lv_indev_t *i, lv_indev_data_t *d) { d->point = F; d->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED; }
static void frame(void) { T += 20; lv_indev_read(in); lv_timer_handler(); clock_t c = clock(); lv_refr_now(NULL); cpu += clock() - c; frames++; }
static void zero(void) { logs = notes = wakes = above = frames = 0; sent = 0; cpu = 0; }
static void rep(const char *w) { printf("%s logs %d notes %d wakes %d above %d kpx %ld us %d y %d held %d\n", w, logs, notes, wakes, above, frames ? sent / frames / 1000 : 0, (int)(frames ? cpu / frames * 1e6 / CLOCKS_PER_SEC : 0), (int)lv_obj_get_scroll_y(s_grid), held()); }
static void shot(const char *dir, int k) { char p[200]; snprintf(p, 200, "%s/%d.bin", dir, k); FILE *f = fopen(p, "wb"); fwrite(glass, 1, sizeof(glass), f); fclose(f); }
int main(int c, char **v)
{
    lv_init(); lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(466, 466); lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, strip, NULL, sizeof(strip), LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, flush);
    in = lv_indev_create(); lv_indev_set_type(in, LV_INDEV_TYPE_POINTER); lv_indev_set_read_cb(in, rd);
    lv_obj_t *p = lv_screen_active(); lv_obj_set_style_bg_color(p, lv_color_black(), 0); lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    s_n = 60; for (int i = 0; i < s_n; i++) s_items[i].id = 100 - i;
    gallery_build(p); make_tiles(); read_all_wanted(); frame();
    if (c > 1) {   // the glass at rest, scrolled to a few places
        int ys[] = { 0, 7, 98, 155, 1000, 2443, 99999 };
        for (int k = 0; k < 7; k++) { lv_obj_scroll_to_y(s_grid, ys[k], LV_ANIM_OFF); read_all_wanted(); frame(); shot(v[1], k); }
        return 0;
    }
    rep("opened"); zero();
    F = (lv_point_t){ 233, 400 }; down = true; frame(); zero();
    for (int i = 0; i < 30; i++) { F.y -= 9; frame(); read_all_wanted(); }
    rep("finger");
    down = false; for (int i = 0; i < 150; i++) { frame(); read_all_wanted(); }
    rep("ended"); zero();
    F = (lv_point_t){ 233, 70 }; down = true; frame(); for (int i = 0; i < 10; i++) { F.y += 12; frame(); } rep("fromtitle");   // a finger on the title scrolls it
    down = false; for (int i = 0; i < 150; i++) { frame(); read_all_wanted(); } zero();
#if NEWCODE
    F = (lv_point_t){ 233, 440 }; down = true; frame();   // a hard flick with the card not answering at all
    for (int i = 0; i < 10; i++) { F.y -= 42; frame(); }
    down = false; for (int i = 0; i < 150; i++) frame();
    rep("jumped");
    read_all_wanted(); zero(); rep("rest"); call = true; gallery_call_room(); rep("call"); call = false; drawing = true; window_update(); rep("drawing"); drawing = false; s_view = p; window_update(); rep("view"); s_view = NULL;
#endif
    return 0;
}
'''


def build(t):
    code = [cut("static void bind_thumb(int i, uint16_t *px)", "static void opa_exec("), H.func(G, "static void make_tiles(void)\n{"),
            H.func(G, "void gallery_build(lv_obj_t *panel)")]
    a, inc = H.lib()
    Path(t, "t.c").write_text(PROG.replace("@@CODE@@", "\n".join(code)))
    subprocess.run(["cc", "-w", f"-DNEWCODE={int(NEW)}", *inc, f"-I{LOGIC}", f"-I{H.FW}", f"{t}/t.c", str(LOGIC / "gallery_logic.c"),
                    str(H.FW / "inter_semibold_26.c"), str(H.FW / "inter_regular_22.c"), str(a), "-lm", "-o", f"{t}/t"], check=True)
    return f"{t}/t"


@unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
class Scroll(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as t:
            cls.out = subprocess.run([build(t)], check=True, capture_output=True, text=True, timeout=30).stdout
        cls.st = {}
        for l in cls.out.splitlines():
            w = l.split()
            if len(w) > 3 and w[1] == "logs":
                cls.st[w[0]] = {w[i]: int(w[i + 1]) for i in range(1, len(w), 2)}

    def test_a_step_does_nothing_but_scroll(self):
        f = self.st["finger"]
        self.assertGreater(f["y"], 200, self.out)
        self.assertEqual((f["logs"], f["notes"]), (0, 0), self.out)
        self.assertLessEqual(f["wakes"], 5, self.out)     # 30 steps, 250 px: only when a row changed
        self.assertEqual(self.st["ended"]["logs"], 0, self.out)   # every tile was there in time: nothing said

    def test_the_title_strip_is_left_alone(self):
        self.assertEqual(self.st["finger"]["above"], 0, self.out)
        self.assertLessEqual(self.st["finger"]["kpx"], 172, self.out)   # 466 x 368, not the whole glass (217)

    def test_a_finger_on_the_title_still_scrolls(self):
        self.assertLess(self.st["fromtitle"]["y"], self.st["ended"]["y"], self.out)

    def test_empty_tiles_are_counted(self):
        self.assertRegex(self.out, r"log gallery: scroll showed [1-9]\d* empty tiles, the longest for [1-9]\d* ms, [1-9]\d* still empty")

    def test_what_is_held(self):
        self.assertEqual((self.st["opened"]["held"], self.st["rest"]["held"]), (24, 24), self.out)
        self.assertLessEqual(self.st["call"]["held"], 18, self.out)
        self.assertLessEqual(self.st["view"]["held"], 18, self.out)
        self.assertLessEqual(self.st["drawing"]["held"], 18, self.out)   # one asked for in a call that has ended: its room comes first


class ThumbRead(unittest.TestCase):
    """a saved thumbnail comes off the card in 8 KB pieces (6 of them), not stdio's 128 bytes; no buffer: in one ask"""
    def test_pieces(self):
        code = cut("#define CARD_BUF 8192", "// a tile's thumbnail: its .thm, else")
        prog = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <fcntl.h>
#include <unistd.h>
#include "gallery_logic.h"
#include "iram_logic.h"
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_DMA 2
#define PSRAM_ROOM_SPARE 0
#define heap_caps_free free
#define heap_caps_malloc(n, c) malloc(n)
static size_t room; static size_t heap_caps_get_free_size(int c) { return room; } static size_t heap_caps_get_largest_free_block(int c) { return room; }
static void *psram_malloc_if_room(size_t n, size_t s) { return malloc(n); }
static long long esp_timer_get_time(void) { return 0; }
static int asks; static ssize_t cread(int f, void *b, size_t n) { asks++; return read(f, b, n); }
#define read cread
''' + code + r'''
int main(int c, char **v) {
    static uint8_t d[GALLERY_THUMB_BYTES]; for (int i = 0; i < GALLERY_THUMB_BYTES; i++) d[i] = i * 7 + i / 251;
    FILE *f = fopen(v[1], "wb"); fwrite(d, 1, sizeof(d), f); fclose(f);
    for (int k = 0; k < 2; k++) {
        room = k ? 200000 : 20000; card_buf_get(); asks = 0;
        uint8_t *p = (uint8_t *)thumb_read(v[1]); printf("%d %d %d ", s_cbuf != NULL, asks, p && !memcmp(p, d, sizeof(d))); free(p);
    }
    truncate(v[1], 40000); printf("%d %d", thumb_read(v[1]) == NULL, thumb_read("/nope") == NULL); card_buf_free(); return s_cbuf != NULL;
}'''
        with tempfile.TemporaryDirectory() as t:
            Path(t, "r.c").write_text(prog)
            subprocess.run(["cc", "-w", "-fsanitize=address", f"-I{H.FW}", f"{t}/r.c", str(H.FW / "iram_logic.c"), "-o", f"{t}/r"], check=True)
            out = subprocess.run([f"{t}/r", f"{t}/x.thm"], check=True, capture_output=True, text=True).stdout
        self.assertEqual(out, "0 1 1 1 6 1 1 1")

    def test_fast_memory_only_while_reading(self):
        w = H.func(G, "static void worker(void *arg)")
        self.assertIn("if (full || s_view || live_busy()) card_buf_free();", w)
        self.assertIn("if (want < 0) { card_buf_free();", w)
        self.assertIn("if (!s_view && !live_busy()) card_buf_get();", w)
        self.assertLess(w.rindex("card_buf_free();"), w.index("vTaskDeleteWithCaps(NULL);"))


class NeverWaits(unittest.TestCase):
    def test_scroll_never_waits_for_a_picture(self):
        for f in ("static void window_set(bool force)", "static void grid_scroll_end_cb("):
            b = H.func(G, f)
            for bad in ("thumb_get", "read_all", "fopen", "vTaskDelay", "ulTaskNotifyTake", "mem_note", "heap_caps_get_"):
                self.assertNotIn(bad, b)
        self.assertRegex(G, r"static void grid_scroll_cb\(lv_event_t \*e\) \{ \(void\)e; window_set\(false\); \}")

    def test_ahead_only_while_still(self):
        w = H.func(G, "static void worker(void *arg)")
        self.assertIn("if (want >= 0 && away > 1 && (grid_moving() || heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < GALLERY_AHEAD_FREE)) want = -1;", w)

    def test_given_back(self):
        self.assertIn('mem_note("gallery closed");', H.func(G, "void gallery_hidden(void)"))
        live = (H.FW / "live.c").read_text()
        for f in ("bool live_start(", "bool live_sim_start(void)"):
            b = H.func(live, f)
            self.assertGreater(b.index("gallery_call_room();"), b.index("atomic_exchange(&s_busy, true)"))


if __name__ == "__main__":
    unittest.main()
