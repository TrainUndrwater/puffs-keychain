"""An open drawing, pulled down by a finger (30 Dec): back to the grid, never home. gallery.c's own code, real LVGL, a finger."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

import lvgl_host as H

G, N = (H.FW / "gallery.c").read_text(), (H.FW / "nav.c").read_text()
cut = lambda a, b: G[G.index(a):G.index(b, G.index(a))]  # noqa: E731

PROG = r'''
#include "lvgl.h"
#include "ui_drag.h"
#include "gesture_physics.h"
#include "gallery_logic.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define use_log(...)
#define ESP_LOGI(...)
static long long esp_timer_get_time(void) { return lv_tick_get() * 1000LL; }
static void ui_meas_begin(const char *w) {} static void ui_meas_end(const char *w) {}
void ui_drag_begin(ui_drag_t *g, int32_t pos) { gp_track_reset(&g->tr); g->p0 = pos; g->d = 0; gp_track(&g->tr, lv_tick_get(), pos); }
int32_t ui_drag_move(ui_drag_t *g, int32_t pos) { gp_track(&g->tr, lv_tick_get(), pos); g->d = pos - g->p0; return g->d; }
float ui_drag_velocity(const ui_drag_t *g) { return gp_velocity(&g->tr); }
bool ui_drag_past_half(float pos, float v, float d) { return gp_project(pos, v) > d / 2; }
void ui_grow_spring(void *o, gp_apply_cb a, gp_done_cb d, float f, float t) { gp_spring(o, a, d, f, t, 0, 0.40f, 0.90f); }
static bool s_paging, s_growing, s_dragging, s_dragged, s_shrinking; static int s_cur = 1, s_pg_to, s_tiles = 3, CLOSED; static float s_pg_x;
static lv_point_t s_drag_down, s_drag_from, s_drag_to; static ui_drag_t s_dg, s_pg; static uint32_t s_drag_frames; static int64_t s_drag_us;
static lv_obj_t *s_view, *s_vimg, *s_pill, *s_dots, *s_tile[3]; static uint16_t *s_full, *s_thumb[3]; static lv_image_dsc_t s_fdsc, s_tdsc[3];
#define UI_PAGER_W 466
static void page_settled(void *o) {} static void page_apply(void *o, int32_t v) {} static void page_begin(lv_point_t p) {} static void page_release(lv_point_t p) {}
static float ui_carousel_follow(float a, int b, int c) { return a; } static bool voicechat_bar_home(void) { return false; } static void home_mic_hide_now(void) {}
static void view_close(void) { CLOSED++; gp_spring_stop(s_vimg); lv_obj_delete(s_view); s_view = s_vimg = NULL; s_shrinking = false; }
@CODE@
static struct { lv_obj_t *panel, *scroller; bool top; } s_pd;
@PULL@
static uint8_t strip[466 * 466 * 2]; static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { lv_display_flush_ready(d); }
static lv_point_t F; static bool down; static void rd(lv_indev_t *i, lv_indev_data_t *d) { d->point = F; d->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED; }
static void go(int ms) { for (int k = 0; k < ms; k += 10) { lv_tick_inc(10); lv_timer_handler(); } }
static void slide(int y0, int y1, int ms) { F = (lv_point_t){ 233, y0 }; down = true; go(40); for (int k = 10; k <= ms; k += 10) { F.y = y0 + (y1 - y0) * k / ms; go(10); } }
static void open_it(lv_obj_t *p)
{
    s_view = lv_obj_create(p); lv_obj_remove_style_all(s_view); lv_obj_set_size(s_view, 466, 466);
    @FLAGS@
    lv_obj_add_event_cb(s_view, view_event_cb, LV_EVENT_ALL, NULL);
    s_vimg = lv_image_create(s_view); lv_obj_remove_flag(s_vimg, LV_OBJ_FLAG_CLICKABLE); lv_obj_center(s_vimg); s_pill = lv_obj_create(s_view); s_dots = lv_obj_create(s_view);
    lv_obj_remove_flag(s_pill, LV_OBJ_FLAG_CLICKABLE); lv_obj_remove_flag(s_dots, LV_OBJ_FLAG_CLICKABLE); s_dragging = s_dragged = s_shrinking = false; go(30);
}
int main(void)
{
    lv_init(); lv_display_t *d = lv_display_create(466, 466); lv_display_set_buffers(d, strip, NULL, sizeof strip, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, flush);
    lv_indev_t *in = lv_indev_create(); lv_indev_set_type(in, LV_INDEV_TYPE_POINTER); lv_indev_set_read_cb(in, rd);
    lv_obj_t *p = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(p); lv_obj_set_size(p, 466, 466);
    for (int i = 0; i < 3; i++) { s_tile[i] = lv_image_create(p); lv_obj_set_pos(s_tile[i], 155 * i, 98); lv_obj_set_size(s_tile[i], 155, 155);
        s_thumb[i] = calloc(155 * 155, 2); s_tdsc[i] = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = 155, .h = 155, .stride = 310 }, .data_size = 155 * 310, .data = (void *)s_thumb[i] }; }
    s_pd.panel = p; pd_find_scroller((lv_point_t){ 233, 200 }); assert(s_pd.top);      /* the grid: a pull at its top is the app's, home */
    open_it(p);
    for (int y = 20; y < 460; y += 40) { pd_find_scroller((lv_point_t){ 233, y }); assert(!s_pd.top); }   /* the drawing: never */
    slide(150, 190, 200); int y1 = lv_obj_get_style_translate_y(s_vimg, 0); if (!s_dragging || y1 < 24 || y1 > 30) { printf("y %d drag %d\n", y1, s_dragging); return 1; }            /* it follows (from where it was sure, 10 px) */
    go(200); down = false; go(20); int y = lv_obj_get_style_translate_y(s_vimg, 0); assert(y > 0 && y <= 30);
    F.y = 200; down = true; go(30); F.y = 215; go(20); assert(s_dragging); assert(lv_obj_get_style_translate_y(s_vimg, 0) <= y + 6); down = false; go(900);   /* caught on its way back: no jump */
    if (!CLOSED) assert(lv_obj_get_style_translate_y(s_vimg, 0) == 0 && s_view && !s_dragging);           /* let go early: open again */
    if (CLOSED) { CLOSED = 0; open_it(p); }
    slide(150, 330, 300); go(150); assert(lv_obj_get_style_translate_y(s_vimg, 0) == 170 || lv_obj_get_style_translate_y(s_vimg, 0) >= 160); down = false; go(20);
    assert(s_shrinking && !CLOSED && lv_image_get_src(s_vimg) == &s_tdsc[1]); int s0 = lv_image_get_scale(s_vimg); go(60); assert(lv_image_get_scale(s_vimg) < s0);
    int ms = 80; while (!CLOSED && ms < 900) { go(10); ms += 10; } assert(CLOSED == 1 && ms < 600);       /* into its tile, and the grid is there */
    open_it(p); slide(150, 230, 60); down = false; go(700); assert(CLOSED == 2);                          /* a flick */
    open_it(p); slide(300, 200, 100); down = false; go(100); assert(CLOSED >= 2);
    printf("ok\n"); return 0;
}
'''


class Swipe(unittest.TestCase):
    @unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
    def test_down_is_the_grid(self):
        code = cut("#define DRAG_START_PX", "static void drag_release(void)\n{") + H.func(G, "static void drag_release(void)\n{")
        view = H.func(G, "static void view_event_cb(lv_event_t *e)")
        flags = re.search(r"lv_obj_add_flag\(s_view, [^;]*;", G)[0] + " " + re.search(r"lv_obj_remove_flag\(s_view, [^;]*;", G)[0]
        pull = H.func(N, "static void pd_find_scroller(lv_point_t p)")
        a, inc = H.lib()
        with tempfile.TemporaryDirectory() as t:
            Path(t, "t.c").write_text(PROG.replace("@CODE@", code + view).replace("@PULL@", pull).replace("@FLAGS@", flags))
            subprocess.run(["cc", "-w", "-g", "-fsanitize=address", *inc, f"-I{H.FW}", "t.c", str(H.FW / "gesture_physics.c"), str(H.FW / "gallery_logic.c"), str(a), "-lm", "-o", "t"], cwd=t, check=True)
            r = subprocess.run(["./t"], cwd=t, capture_output=True, text=True, timeout=60)
        self.assertEqual((r.returncode, r.stdout.splitlines()[-1:]), (0, ["ok"]), r.stdout[-1500:] + r.stderr[-2500:])

    def test_a_swipe_is_no_push_and_delete_goes_first(self):
        p = (H.FW / "press_force.c").read_text()
        self.assertIn(">= HP_MOVE_PX) press_force_left();", p)                       # it moved: no push any more
        px = lambda n, t: int(re.search(rf"#define {n} +(\d+)", t)[1])  # noqa: E731
        self.assertLess(px("HP_MOVE_PX", (H.FW / "home_picker_logic.h").read_text()), px("DRAG_START_PX", G))   # ... before the drawing is dragged
        self.assertIn("if (s_gallery && s_panel == s_gallery && gallery_menu_up()) return false;", H.func(N, "static bool pd_panel_ok(void)"))
        self.assertIn("if (lv_event_get_code(e) == LV_EVENT_RELEASED) gallery_menu_back();", (H.FW / "gallery_menu.c").read_text())


if __name__ == "__main__":
    unittest.main()
