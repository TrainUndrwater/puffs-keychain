"""31 Dec: an open drawing's caption took the finger (LVGL makes every plain object clickable), faded out too: a push, a tap or a
pull that began on it, the glass's middle with a two-line name, never reached the drawing. gallery.c's own caption, real LVGL."""
import unittest

import lvgl_host as H

G = (H.FW / "gallery.c").read_text()
PROG = r'''
#include "lvgl.h"
#include <stdio.h>
@DEFS@
static lv_obj_t *s_view, *s_pill, *s_plabel, *s_ptime;
#define inter_regular_22 lv_font_montserrat_14
#define inter_semibold_16 lv_font_montserrat_14
static uint8_t strip[466 * 40 * 2]; static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { lv_display_flush_ready(d); }
static lv_point_t F; static bool down; static void rd(lv_indev_t *i, lv_indev_data_t *d) { d->point = F; d->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED; }
static void go(int ms) { for (int k = 0; k < ms; k += 10) { lv_tick_inc(10); lv_timer_handler(); } }
static int LANDED, TAPS; static void ev(lv_event_t *e) { if (lv_event_get_code(e) == LV_EVENT_PRESSED) LANDED++; else TAPS++; }
int main(void)
{
    lv_init(); lv_display_t *d = lv_display_create(466, 466); lv_display_set_buffers(d, strip, NULL, sizeof strip, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, flush);
    lv_indev_t *in = lv_indev_create(); lv_indev_set_type(in, LV_INDEV_TYPE_POINTER); lv_indev_set_read_cb(in, rd);
    s_view = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(s_view); lv_obj_set_size(s_view, 466, 466); lv_obj_add_flag(s_view, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_view, ev, LV_EVENT_PRESSED, NULL); lv_obj_add_event_cb(s_view, ev, LV_EVENT_SHORT_CLICKED, NULL);
@PILL@
    lv_label_set_text(s_plabel, "a name\\nof two lines"); lv_label_set_text(s_ptime, "Today"); lv_obj_set_style_min_height(s_pill, 90, 0); go(30);
    lv_area_t a; lv_obj_get_coords(s_pill, &a); F = (lv_point_t){ (a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2 };
    for (int k = 0; k < 2; k++) {   /* seen, then faded out */
        down = true; go(60); down = false; go(60);
        lv_obj_set_style_opa(s_pill, LV_OPA_TRANSP, 0); go(30);
    }
    printf("%d %d", LANDED, TAPS); return 0;
}
'''


class CaptionTouch(unittest.TestCase):
    @unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
    def test_a_finger_on_the_caption_is_the_drawings(self):
        a = G.index("        s_pill = lv_obj_create(s_view);")
        pill = G[a:G.index("\n    }\n", a)]
        defs = "\n".join(x for x in G.splitlines() if x.startswith("#define CAP_"))
        self.assertEqual(H.run(PROG.replace("@DEFS@", defs).replace("@PILL@", pill)), "2 2")


if __name__ == "__main__":
    unittest.main()
