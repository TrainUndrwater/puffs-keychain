"""The Gallery's header in real LVGL (owner, 22 Dec 6:48 PM photo: "Need to add space above gallery": the grab bar ran
through the title). The firmware's own gallery_build and ui_sheet_grabber: the title clears the bar by the sheets' gap
(UI_SHEET_TOP, as Settings and Cameras), the first row clears the title. GALLERY_PPM=<file> writes the screen."""
import os
import unittest

import lvgl_host as H

GAL = (H.FW / "gallery.c").read_text()
DRAG = (H.FW / "ui_drag.c").read_text()


def program():
    return "\n".join(['''#include "lvgl.h"
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include "ui_status.h"
#include "gallery_logic.h"
''', "\n".join(l for l in (H.FW / "ui_drag.h").read_text().splitlines() if l.startswith("#define UI_SHEET_GRAB")), '''
LV_FONT_DECLARE(inter_semibold_26) LV_FONT_DECLARE(inter_regular_22)
typedef void *SemaphoreHandle_t;
static SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (void *)1; }
static SemaphoreHandle_t s_mu; static lv_obj_t *s_panel, *s_grid, *s_title, *s_empty;
static void grid_scroll_cb(lv_event_t *e) {} static void grid_scroll_end_cb(lv_event_t *e) {}
static void ui_meas_scroll(lv_obj_t *o, const char *n) {}   // the tear meter (27 Dec): not measured here
''', H.func(GAL, "void gallery_build(lv_obj_t *panel)"), H.func(DRAG, "void ui_sheet_grabber(lv_obj_t *sheet, int y)"), '''
static uint8_t fb[466 * 466 * 2];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { lv_display_flush_ready(d); }
static void put(const char *n, lv_obj_t *o) { lv_area_t a; lv_obj_get_coords(o, &a); printf("%s %d %d\\n", n, (int)a.y1, (int)a.y2 + 1); }
int main(int argc, char **argv)
{
    lv_init();
    lv_display_t *d = lv_display_create(466, 466);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, fb, NULL, sizeof(fb), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(d, flush);
    lv_obj_t *panel = lv_screen_active();
    lv_obj_set_style_bg_color(panel, lv_color_black(), 0);
    gallery_build(panel);
    for (int i = 0; i < 9; i++) {   // tiles where make_tiles puts them
        lv_obj_t *t = lv_obj_create(s_grid);
        lv_obj_remove_style_all(t);
        lv_obj_set_size(t, GALLERY_TILE, GALLERY_TILE);
        lv_obj_set_pos(t, gallery_tile_x(i), gallery_tile_y(i) - GALLERY_GRID_Y);
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(t, lv_color_hex(0x3050A0 + i * 0x101010), 0);
    }
    ui_sheet_grabber(panel, UI_SHEET_GRAB_Y);
    lv_obj_update_layout(panel);
    put("bar", lv_obj_get_child(panel, lv_obj_get_child_count(panel) - 1));
    put("title", lv_obj_get_child(panel, 2));
    put("row", lv_obj_get_child(s_grid, 0));
    printf("pill %d %d\\n", 16, UI_PILL_BOTTOM);
    if (argc > 1) {
        lv_obj_t *s = lv_obj_create(panel);   // a stand-in for the status pill (top layer on Puffs)
        lv_obj_remove_style_all(s);
        lv_obj_set_size(s, 92, UI_PILL_BOTTOM - 16);
        lv_obj_set_pos(s, 187, 16);
        lv_obj_set_style_radius(s, 15, 0);
        lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(s, lv_color_hex(0x3A3A3D), 0);
        lv_refr_now(d);
        FILE *o = fopen(argv[1], "wb");
        fprintf(o, "P6 466 466 255\\n");
        for (int i = 0; i < 466 * 466; i++) {
            uint16_t v = ((uint16_t *)fb)[i];
            fputc((v >> 11) << 3, o); fputc(((v >> 5) & 63) << 2, o); fputc((v & 31) << 3, o);
        }
        fclose(o);
    }
    return 0;
}
'''])


@unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
class GalleryHeader(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        out = H.run(program(), H.FW / "inter_semibold_26.c", H.FW / "inter_regular_22.c",
                    args=os.environ.get("GALLERY_PPM", "").split())
        cls.at = {n: (int(a), int(b)) for n, a, b in (l.split() for l in out.splitlines())}

    def test_title_clears_the_bar(self):
        bar, title = self.at["bar"], self.at["title"]
        self.assertEqual(bar, (48, 54))
        self.assertEqual(title[0], 66)              # UI_SHEET_TOP: 12 px under the bar, as Settings' first row
        self.assertGreaterEqual(title[0], bar[1] + 12)
        self.assertGreaterEqual(bar[0], self.at["pill"][1])

    def test_grid_clears_the_title(self):
        self.assertGreaterEqual(self.at["row"][0], self.at["title"][1] + 12)

    def test_shared_constant(self):
        self.assertIn("lv_obj_align(t, LV_ALIGN_TOP_MID, 0, UI_SHEET_TOP);", GAL)


if __name__ == "__main__":
    unittest.main()
