"""A pressed row on Now grows whole: corners, picture and words (30 Dec: it turned square). The real
ui_grow.c on real LVGL, drawn in strips as on Puffs."""
import os
import pathlib
import re
import tempfile
import unittest

import lvgl_host as H

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware/main"
SRC = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "lvgl.h"
#include "misc/cache/instance/lv_image_cache.h"
#include "now_logic.h"
#include "ui_grow.h"
#include "ui_grow_logic.h"
void use_log(const char *f, ...) { (void)f; }
size_t heap_caps_get_free_size(int c) { return 4 << 20; }
bool ui_layer_drain(lv_layer_t *l, const char *w) { while (l->draw_task_head) { lv_draw_dispatch_wait_for_request(); lv_draw_dispatch(); } return true; }
static uint16_t fb[466 * 466], strip[466 * 40];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p)
{
    int w = lv_area_get_width(a), st = lv_draw_buf_width_to_stride(w, LV_COLOR_FORMAT_RGB565);
    for (int y = a->y1; y <= a->y2; y++) memcpy(fb + y * 466 + a->x1, p + (y - a->y1) * st, w * 2);
    lv_display_flush_ready(d);
}
static uint32_t ms; static uint32_t tick(void) { return ms; }
static void run(int n) { for (int i = 0; i < n; i += 5) { ms += 5; lv_timer_handler(); } }
static int lit(int x, int y) { return fb[y * 466 + x] != 0; }
static int bad;
static void look(const char *when, const now_place_t *p, int k)
{
    float s = (float)k / 4096, W = p->w * s, H = p->h * s, r = p->r * s, l = p->x + (p->w - W) / 2, t = p->y + (p->h - H) / 2;
    for (int y = (int)t - 3; y < t + H + 3; y++) for (int x = 0; x < 466; x++) {
        float cx = x + .5f, cy = y + .5f, qx = fabsf(cx - l - W / 2) - (W / 2 - r), qy = fabsf(cy - t - H / 2) - (H / 2 - r);
        float d = hypotf(fmaxf(qx, 0), fmaxf(qy, 0)) + fminf(fmaxf(qx, qy), 0) - r;
        if (d < -1.5f && !lit(x, y)) { if (bad++ < 4) printf("%s: hole at %d,%d\n", when, x, y); }
        if (d > 1.5f && y > p->y - 5 && y < p->y + p->h + 5 && lit(x, y)) { if (bad++ < 4) printf("%s: lit outside at %d,%d\n", when, x, y); }
        if (lit(x, y) && hypotf(cx - 233, cy - 233) > 233.5f) { if (bad++ < 4) printf("%s: off the glass\n", when); }
    }
}
int main(int n, char **v)
{
    lv_init(); lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(466, 466);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_flush_cb(d, flush); lv_display_set_buffers(d, strip, NULL, sizeof strip, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
    static uint16_t sky[430 * NOW_CELL_H];
    for (int y = 0; y < NOW_CELL_H; y++) for (int x = 0; x < 430; x++) sky[y * 430 + x] = (uint16_t)((10 + y / 6) << 11 | (20 + x / 14) << 5 | 24);
    static lv_image_dsc_t im = { .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .h = NOW_CELL_H }, .data = (const uint8_t *)sky, .data_size = sizeof sky };
    int shown = 0;
    for (int top = 0; top < 2; top++) for (int wx = 0; wx < 2; wx++) for (int b = 0; b < 2; b++) {
        now_place_t p[NOW_CELLS]; int k = now_rows(top ? TOP_EVENT : TOP_NONE, wx, b ? BOTTOM_AGAIN : BOTTOM_NONE, p) - 1;   /* (the slider grows by itself) */
        for (int i = 0; i < k; i++) for (int pic = 0; pic < 2; pic++) {
            lv_obj_t *pg = lv_obj_create(lv_screen_active()), *c; lv_obj_remove_style_all(pg); lv_obj_set_size(pg, 466, 466);
            if (pic) { im.header.w = p[i].w; im.header.h = p[i].h; im.data_size = p[i].w * 2 * p[i].h; im.header.stride = p[i].w * 2; lv_image_cache_drop(&im); c = lv_image_create(pg); lv_image_set_src(c, &im); }
            else { c = lv_obj_create(pg); lv_obj_remove_style_all(c); lv_obj_set_style_bg_color(c, lv_color_hex(0x2c2c30), 0); lv_obj_set_style_bg_opa(c, 255, 0); }
            lv_obj_set_size(c, p[i].w, p[i].h); lv_obj_set_pos(c, p[i].x, p[i].y); lv_obj_set_style_radius(c, p[i].r, 0);
            lv_obj_t *l = lv_label_create(c); lv_label_set_text(l, "Rain stops at 11 PM"); lv_obj_set_style_text_color(l, lv_color_white(), 0); lv_obj_set_style_text_font(l, &lv_font_montserrat_28, 0); lv_obj_set_pos(l, 50, p[i].h / 2 - 18);
            run(60); look("still", &p[i], 4096);
            static uint16_t was[466 * 466]; memcpy(was, fb, sizeof was);
            int most = ui_grow_most(p[i].x, p[i].y, p[i].w, p[i].h, p[i].r);
            ui_grow_press(c); run(100);
            if (ui_grow_up() && !memcmp(was, fb, sizeof was)) { bad++; printf("nothing grew in 0.1 s\n"); }
            run(900); look("pressed", &p[i], most);
            if (n > 1 && k == 3 && i == 1 && pic) { FILE *f = fopen(v[1], "wb"); fwrite(fb, 1, sizeof fb, f); fclose(f); }
            if (most > 4096) shown++;
            for (int y = 446; y < 466; y++) for (int x = 0; x < 466; x++) bad += lit(x, y);
            ui_grow_release(); run(1200);
            if (ui_grow_up() || memcmp(was, fb, sizeof was)) { bad++; printf("not itself again\n"); }
            ui_grow_press(c); run(60); lv_obj_delete(pg); run(60);
            if (ui_grow_up()) { bad++; printf("outlived its page\n"); }
        }
    }
    lv_obj_t *pg = lv_obj_create(lv_screen_active()), *c = lv_obj_create(pg);     /* a see-through tile on a page of one colour: Speakers */
    lv_obj_remove_style_all(pg); lv_obj_set_size(pg, 466, 466); lv_obj_set_style_bg_color(pg, lv_color_hex(0x583020), 0); lv_obj_set_style_bg_opa(pg, 255, 0);
    lv_obj_remove_style_all(c); lv_obj_set_size(c, 186, 104); lv_obj_set_pos(c, 140, 180); lv_obj_set_style_radius(c, 34, 0); lv_obj_set_style_bg_color(c, lv_color_white(), 0); lv_obj_set_style_bg_opa(c, 36, 0);
    run(60); uint16_t page = fb[180 * 466 + 140], tile = fb[232 * 466 + 233];
    ui_grow_press(c); run(1000);
    #define NOT(x, y, v, w) if (fb[(y) * 466 + (x)] != (v)) { bad++; printf("tile: %s at %d,%d is %04x, not %04x\n", w, x, y, fb[(y) * 466 + (x)], v); }
    NOT(233, 232, tile, "middle") NOT(138, 232, tile, "grown edge") NOT(140, 180, page, "corner") NOT(137, 178, page, "outer corner") NOT(325, 283, page, "corner")
    lv_obj_set_style_bg_opa(c, 255, 0); ui_grow_look(c); run(40); NOT(233, 232, 0xFFFF, "white at once") NOT(138, 232, 0xFFFF, "white edge") NOT(140, 180, page, "corner, white")
    ui_grow_release(); run(1200); NOT(138, 232, page, "back") NOT(233, 232, 0xFFFF, "still white") if (ui_grow_up()) bad++;
    printf("%d bad, %d grew", bad, shown);
    return 0;
}
"""

PULL = r"""
#include <stdio.h>
#include "lvgl.h"
#include "ui_sheet_pull.h"
#include "ui_drag.h"
static lv_timer_cb_t T; static lv_point_t P; static bool down; static int begun, y;
lv_timer_t *ui_touch_tick_create(lv_timer_cb_t cb, void *u) { T = cb; return NULL; }
void ui_touch_tick_idle(lv_timer_t *t) {}
void ui_press_cancel(void) {}
bool ui_fps_down_point(lv_point_t *p) { return false; }
void ui_drag_begin(ui_drag_t *g, int32_t v) { g->p0 = v; g->d = 0; }
int32_t ui_drag_move(ui_drag_t *g, int32_t v) { return g->d = v - g->p0; }
float ui_drag_velocity(const ui_drag_t *g) { return 0; }
bool ui_drag_past_half(float d, float v, float full) { return false; }
static bool can(lv_point_t p) { return true; }
static void begin(void) { begun++; } static void move(int32_t v) { y = v; } static void end(bool g, float v) {}
static void rd(lv_indev_t *i, lv_indev_data_t *d) { d->point = P; d->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED; }
static void go(lv_indev_t *in, int up)
{
    begun = y = 0; P = (lv_point_t){ 200, 300 }; down = true;
    for (int i = 0; i <= up; i++) { P.y = 300 - i; lv_indev_read(in); T(NULL); }
    printf("begun %d, moved %d", begun, y); down = false; lv_indev_read(in); T(NULL);
}
int main(void)
{
    lv_init(); lv_display_create(466, 466); lv_indev_t *in = lv_indev_create(); lv_indev_set_type(in, LV_INDEV_TYPE_POINTER); lv_indev_set_read_cb(in, rd);
    static ui_sheet_pull_t s = { UI_SHEET_UP, 3, can, begin, move, end, 20 }; ui_sheet_pull_add(&s);
    printf("16 up: "); go(in, 16); printf("; 60 up: "); go(in, 60); s.slack = 0; printf("; 60 up, no slack: "); go(in, 60); return 0;
}
"""


class Grow(unittest.TestCase):
    def test_every_row_keeps_its_corners_and_grows(self):
        if not H.available():
            self.skipTest("no LVGL here")
        with tempfile.TemporaryDirectory() as d:
            for h in ("esp_heap_caps.h",):
                pathlib.Path(d, h).write_text("#pragma once\n#include <stddef.h>\n#define MALLOC_CAP_SPIRAM 1\nsize_t heap_caps_get_free_size(int);\n")
            srcs = []
            for f in ("ui_grow.c", "ui_grow_logic.c", "ui_shot.c", "now_logic.c", "gesture_physics.c"):
                p = pathlib.Path(d, f)
                p.write_text((FW / f).read_text().replace('#include "esp_heap_caps.h"', f'#include "{d}/esp_heap_caps.h"').replace('#include "use_log.h"', "void use_log(const char *f, ...);"))
                srcs.append(p)
            out = os.environ.get("GROW_OUT")
            got = H.run(SRC, *srcs, args=(out,) if out else ())
        print(got) if out else None
        self.assertRegex(got, r"^0 bad, [1-9]\d* grew$")
        self.assertEqual(got.split(", ")[1], "24 grew")

    def test_one_spring_for_what_grows(self):   # "Expansion animations should follow our standard library", 30 Dec
        self.assertIn("UI_SHEET_RESPONSE, UI_SHEET_DAMPING", (FW / "ui_grow.c").read_text())
        for f in ("status_bubble.c", "now.c"):
            self.assertNotIn("gp_spring(", (FW / f).read_text(), f)
        self.assertEqual((FW / "speaker_tiles.c").read_text().count("gp_spring("), 1)   # its sheet, up and down
        now = (FW / "now.c").read_text()
        self.assertIn("ui_grow_press(o);", now)
        self.assertNotIn("image_recolor", now)              # LVGL leaves the round corners out once a picture is recoloured
        for f in FW.glob("*.c"):
            for m in re.findall(r"gp_spring\([^;]*?(?:grow|GROW)[^;]*;", f.read_text()):
                self.assertIn(f.name, ("home_picker.c",), m)   # the push's pop and its own way back (theirs to keep)

    def test_a_resting_finger_that_wanders_moves_nothing(self):   # the strip of home under Now, 30 Dec 7:21 AM
        if not H.available():
            self.skipTest("no LVGL here")
        with tempfile.TemporaryDirectory() as d:
            p = pathlib.Path(d, "pull.c")
            p.write_text((FW / "ui_sheet_pull.c").read_text().replace('#include "ui_fps.h"', "bool ui_fps_down_point(lv_point_t *p);"))
            got = H.run(PULL, p)
        self.assertEqual(got, "16 up: begun 0, moved 0; 60 up: begun 1, moved -40; 60 up, no slack: begun 1, moved -60")
        self.assertIn("ui_grow_drop();", (FW / "watch.c").read_text().split("static void close_lift_begin(void)\n{")[1][:200])


if __name__ == "__main__":
    unittest.main()
