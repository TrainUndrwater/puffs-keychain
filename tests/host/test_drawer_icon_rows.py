"""28 Dec: the drawer's icons drawn by rows, a copy for the solid middle and LVGL's own mix for the edge, and no second round
mask over them. The real icons_inflate.c in real LVGL: the same pixels as LVGL's own drawing at every place and cut."""
import re
import unittest

import lvgl_host as H

NAV = (H.FW / "nav.c").read_text()
SRC = (H.FW / "icons_inflate.c").read_text()
UNIT = SRC[SRC.index("typedef struct { uint8_t a, b, c, d; } span_t;"):SRC.index("// A frame block if one is free (BB_MIN")]
PROG = r"""
#include "lvgl.h"
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "icons_z.h"
#include <zlib.h>
lv_image_dsc_t ic[IZ_ICON_N];
static lv_image_dsc_t *const s_dsc[IZ_ICON_N] = { &ic[0], &ic[1], &ic[2], &ic[3], &ic[4], &ic[5], &ic[6], &ic[7], &ic[8] };
static int idx(const lv_image_dsc_t *d) { for (int i = 0; i < IZ_ICON_N; i++) if (s_dsc[i] == d) return i; return -1; }
@@UNIT@@
static int off, ran;   // off: LVGL draws them
static int32_t ev(lv_draw_unit_t *u, lv_draw_task_t *t) { return off ? 0 : icon_evaluate(u, t); }
static int32_t di(lv_draw_unit_t *u, lv_layer_t *l) { int32_t n = icon_dispatch(u, l); if (n > 0) ran += n; return n; }
static uint16_t *shot, strip[466 * 40];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) {
    int w = lv_area_get_width(a);
    for (int y = a->y1; y <= a->y2; y++) memcpy(shot + y * 466 + a->x1, p + (y - a->y1) * lv_draw_buf_width_to_stride(w, LV_COLOR_FORMAT_RGB565), w * 2);
    lv_display_flush_ready(d); }
static uint32_t T; static uint32_t tick(void) { return T; }
int main(void) {
    lv_init(); lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(466, 466); lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, strip, NULL, sizeof(strip), LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, flush);
    icon_unit_init(); icon_unit_init(); s_unit->evaluate_cb = ev; s_unit->dispatch_cb = di;
    for (int i = 0; i < IZ_ICON_N; i++) {
        uint8_t *px = malloc(IZ_ICON_BYTES); z_stream z = { 0 }; inflateInit2(&z, -15);
        z.next_in = (void *)iz_icon[i].z; z.avail_in = iz_icon[i].zlen; z.next_out = px; z.avail_out = IZ_ICON_BYTES; inflate(&z, Z_FINISH);
        ic[i] = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565A8, .w = 100, .h = 100, .stride = 200 }, .data_size = IZ_ICON_BYTES, .data = px };
        spans_make(i, px); }
    lv_obj_t *s = lv_screen_active(); lv_obj_set_style_bg_color(s, lv_color_hex(0x7a4fa0), 0);
    lv_obj_set_style_bg_grad_color(s, lv_color_hex(0x102030), 0); lv_obj_set_style_bg_grad_dir(s, LV_GRAD_DIR_VER, 0);
    lv_obj_t *im[IZ_ICON_N];
    for (int i = 0; i < IZ_ICON_N; i++) { im[i] = lv_image_create(s); lv_image_set_src(im[i], &ic[i]); }
    lv_obj_t *top = lv_label_create(s); lv_label_set_text(top, "over the icons"); lv_obj_center(top);
    uint16_t *a = malloc(466 * 466 * 2), *b = malloc(466 * 466 * 2); long bad = 0, icons = 0;
    for (int k = 0; k < 40; k++) {   // every place: cut by the strips, the sides, the top and bottom
        for (int i = 0; i < IZ_ICON_N; i++) lv_obj_set_pos(im[i], (k * 37 + i * 101) % 540 - 70, (k * 53 + i * 67) % 540 - 70);
        T += 50; shot = a; off = 1; ran = 0; lv_obj_invalidate(s); lv_refr_now(NULL); if (ran) puts("LVGL's run used ours");
        shot = b; off = 0; ran = 0; lv_obj_invalidate(s); lv_refr_now(NULL); icons += ran;
        for (int p = 0; p < 466 * 466; p++) bad += a[p] != b[p]; }
    printf("moves bad %ld drawn %d\n", bad, icons > 300);
    ran = 0; for (int i = 0; i < IZ_ICON_N; i++) lv_image_set_scale(im[i], 240); T += 50; lv_refr_now(NULL); printf("pressed ours %d\n", ran);
    ran = 0; for (int i = 0; i < IZ_ICON_N; i++) { lv_image_set_scale(im[i], 256); lv_obj_set_style_image_opa(im[i], 128, 0); } T += 50; lv_refr_now(NULL); printf("faded ours %d\n", ran);
    ran = 0; for (int i = 0; i < IZ_ICON_N; i++) { lv_obj_set_style_image_opa(im[i], 255, 0); lv_obj_set_style_radius(im[i], LV_RADIUS_CIRCLE, 0); } T += 50; lv_refr_now(NULL); printf("rounded ours %d\n", ran);
    int solid = 0; for (int i = 0; i < IZ_ICON_N; i++) for (int y = 0; y < 100; y++) solid += s_span[i][y].c - s_span[i][y].b;
    printf("solid %d of 100\n", solid / (IZ_ICON_N * 100));
    return 0; }
"""


@unittest.skipUnless(H.available(), "LVGL's source isn't here")
class Rows(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.out = H.run(PROG.replace("@@UNIT@@", UNIT), H.FW / "icons_z.c", "-lz")

    def test_same_pixels_everywhere(self):
        self.assertIn("moves bad 0 drawn 1", self.out)
        self.assertNotIn("LVGL's run used ours", self.out)

    def test_anything_else_is_lvgls(self):
        for w in ("pressed", "faded", "rounded"):
            self.assertIn(f"{w} ours 0", self.out)

    def test_most_of_it_is_a_copy(self):
        self.assertGreater(int(re.search(r"solid (\d+)", self.out)[1]), 65)


class Wired(unittest.TestCase):
    def test_no_second_round_mask_over_a_real_icon(self):
        self.assertIn("lv_obj_set_style_radius(t, real ? 0 : LV_RADIUS_CIRCLE, 0);", NAV)

    def test_spans_before_its_pixels_show(self):
        s = H.func(SRC, "bool drawer_icons_step(")
        self.assertLess(s.index("spans_make(pick, out);"), s.index("s_dsc[pick]->data = out;"))
        self.assertIn("icon_unit_init();", H.func(SRC, "bool drawer_icons_begin(void)"))


if __name__ == "__main__":
    unittest.main()
