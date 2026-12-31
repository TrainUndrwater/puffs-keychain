"""In a live call nothing in Messages is ever behind the waveform (owner, 21 Dec 11:59 AM: "GPT narrated a very long
message, and that long white message actually spanned past the listening equalizer ... It's only above"). The real layout
code from nav.c, run in real LVGL."""
import re
import unittest

import lvgl_host as H

N = (H.FW / "nav.c").read_text()


def func(head):
    f = N[N.index(head):]
    return f[:f.index("\n}\n") + 3]


def define(name):
    return re.search(rf"^#define {name}\b.*$", N, re.M).group(0)


PROG = """#include "lvgl.h"
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include "home_mic.h"
#include "voicechat.h"
#include "ui_motion.h"
static uint32_t T; static uint32_t tick(void) { return T; }
void ui_frost_motion(void) {}
void ui_meas_begin(const char *n) {} void ui_meas_end(const char *n) {}
static uint8_t fb[466 * 466 * 2];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { lv_display_flush_ready(d); }
static lv_obj_t *s_chat_list, *s_faint; static bool s_live_call;
""" + "\n".join(define(d) for d in ("CHAT_LIST_H", "CHAT_PAD_TOP_MIN", "CHAT_GAP_GROUP", "LIVE_LIST_H", "LIVE_FLOAT_PX", "LIVE_UNDER")) + """
static int CHAT_PAD_BOTTOM_MIN_(void) { return s_live_call ? LIVE_UNDER + (s_faint ? 0 : LIVE_FLOAT_PX) : 78; }
#define CHAT_PAD_BOTTOM_MIN CHAT_PAD_BOTTOM_MIN_()
""" + func("static int chat_span(void)") + func("static void chat_pads_bottom(void)\n{") + func("static void chat_show_row(lv_obj_t *row)\n{") + """
static void frame(void) { T += 20; lv_timer_handler(); lv_refr_now(NULL); }
static lv_obj_t *row(int h) { lv_obj_t *o = lv_obj_create(s_chat_list); lv_obj_remove_style_all(o); lv_obj_set_size(o, 300, h); return o; }
static void newest(lv_obj_t *r) { ui_glide_lift(s_chat_list); chat_pads_bottom(); chat_show_row(r); ui_glide_go_newest(s_chat_list, UI_MOTION_GLIDE_MS, LIVE_FLOAT_PX); }
static void where(const char *n, lv_obj_t *r) { lv_area_t a, l; lv_obj_get_coords(r, &a); lv_obj_get_coords(s_chat_list, &l);
    printf("%s %d %d %d\\n", n, (int)a.y1, (int)a.y2 + 1, (int)l.y2 + 1); }
int main(void)
{
    lv_init(); lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(466, 466);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, fb, NULL, sizeof(fb), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(d, flush);
    s_chat_list = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(s_chat_list);
    lv_obj_set_size(s_chat_list, 466, CHAT_LIST_H); lv_obj_set_flex_flow(s_chat_list, LV_FLEX_FLOW_COLUMN);
    ui_glide_watch(s_chat_list, NULL);
    for (int i = 0; i < 6; i++) row(60);
    s_live_call = true;
    lv_obj_t *r = row(48); newest(r); frame();
    printf("cap %d\\n", VC_CAP_TOP);
    for (int h = 48; h <= 900; h += 26) {      // a very long answer, a line at a time
        lv_obj_set_height(r, h); newest(r);
        for (int i = 0; i < 3; i++) frame();
        printf("scroll %d\\n", (int)(lv_obj_get_scroll_bottom(s_chat_list) - ui_glide_off(s_chat_list)));
    }
    for (int i = 0; i < 25; i++) frame();
    where("long", r);
    s_live_call = false; lv_obj_t *z = row(40); ui_glide_forget(s_chat_list); chat_pads_bottom(); chat_show_row(z); frame();
    where("after", z);
    return 0;
}
"""


@unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
class UnderTheFrostedStrip(unittest.TestCase):
    def test_a_very_long_answer_stays_above_it(self):
        out = [l.split() for l in H.run(PROG, H.FW / "ui_motion.c").splitlines()]
        got = {k: list(map(int, v)) for k, *v in out}
        cap = got["cap"][0]
        top, bottom, clip = got["long"]
        self.assertEqual(clip, 466)                       # Messages runs under the frosted strip (owner, 22 Dec 7:58 AM)
        self.assertAlmostEqual(bottom, cap - 14 - 18, delta=1)          # yet the last words rest above it, in view
        self.assertLess(top, 0)                           # and the start has gone up
        self.assertTrue(all(int(v[0]) < 80 for k, *v in out if k == "scroll"), out)   # so it keeps following
        self.assertAlmostEqual(got["after"][1], 466 - 78, delta=1)
        self.assertEqual(got["after"][2], 466)   # the call over: the whole screen again

    def test_the_call_keeps_it_full_height(self):
        f = func("void nav_chat_live_call(bool on)")
        self.assertNotIn("lv_obj_set_height(s_chat_list", f)        # no hard edge where the strip begins
        self.assertNotIn("LV_PART_SCROLLBAR", f)                   # the straight bar is gone (curved bar, 22 Dec)
        src = (H.FW / "nav.c").read_text()
        self.assertIn("#define LIVE_UNDER (CHAT_LIST_H - LIVE_LIST_H)", src)
        self.assertIn("if (s_live_call) return LIVE_UNDER + ", src)   # the strip's height in the bottom pad


if __name__ == "__main__":
    unittest.main()
