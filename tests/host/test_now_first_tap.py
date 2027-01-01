"""Now's first tap (31 Dec): watch.c's own pull, spring and landing on real LVGL, with a finger. A row tapped as the page comes to
rest took two taps: the spring's last px and 250 ms more were "still moving"."""
import unittest

import lvgl_host as H

W = (H.FW / "watch.c").read_text()
N = (H.FW / "now.c").read_text()


def fn(s, head):
    i = s.index(head + "\n{")
    return s[i:s.index("\n}\n", i) + 3]


def line(s, head):
    return next(x for x in s.splitlines() if x.startswith(head)) + "\n"


SRC = r"""
#include "lvgl.h"
#include "src/indev/lv_indev_private.h"
#include <stdio.h>
#include "gesture_physics.h"
#include "drag_logic.h"
static int OPENED, HAPTIC, HOME; static bool s_pulling, s_going, s_sheet_drag; static float s_sw_y; static int64_t s_pull_quiet_until; static lv_obj_t *s_list, *s_pull_img, *CELL; static void *s_pull_px;
static int64_t now_ms(void) { return lv_tick_get() + 1000; }
#define use_log(...)
enum { SPRITES_HOLD_PULL, NAV_OPEN_NOW, W_LIST, T_EVENT }; static int s_view = W_LIST; static lv_obj_t *s_list_strip, *s_stack_bg;
static void pull_cover_sync(void) {} static void sprites_hold(int a, bool b) {} static void avatar_cover(bool a) {} static void ui_meas_end_as(const char *a, const char *b, void *c) {} static void nav_open_log_end(int a, bool b) {} static void now_opened(void) {}
static bool now_scroll_moving(void) { return false; } static lv_obj_t *view_root(void) { return s_list; } static void press_look(lv_obj_t *o, bool in) {} static void event_map(void) {} static void ui_haptic_tap(void) { HAPTIC++; }
static void pull_pic_drop(bool back) { if (!s_pull_px) return; lv_obj_remove_flag(s_list, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(s_pull_img, LV_OBJ_FLAG_HIDDEN); s_pull_px = NULL; }
static void tap_go(void *u) { OPENED++; }
static struct { lv_point_t p0; bool no; } s_tp;
bool watch_pull_land(void);
""" + line(W, "static bool list_moving(void)") + line(W, "bool watch_list_moving(void)") + line(W, "#define PULL_NEAR") + line(W, "static bool pull_lands(void)") \
    + fn(W, "static void pull_press_cb(lv_event_t *e)   // on its picture: the live page takes its place, and this same touch begins again there") + fn(W, "static void sw_apply(void *o, int32_t v)") \
    + fn(W, "static void pull_done_open(void *o)") + fn(W, "bool watch_pull_land(void)") + fn(N, "static void tap_cb(lv_event_t *e)") + r"""
static lv_point_t P; static bool DOWN; static uint32_t buf[466 * 40];
static void shown(lv_display_t *d, const lv_area_t *a, uint8_t *p) { lv_display_flush_ready(d); }
static void rd(lv_indev_t *i, lv_indev_data_t *d) { d->point = P; d->state = DOWN ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED; }
static void run(int ms) { for (int k = 0; k < ms; k += 5) { lv_tick_inc(5); lv_timer_handler(); } }
static void home_cb(lv_event_t *e) { HOME++; }
static void pull(bool pic)          /* let go 60 px in: the page springs open */
{
    run(400); OPENED = HAPTIC = HOME = 0; s_pulling = true; s_going = false; s_pull_px = pic ? &P : NULL;
    lv_obj_set_flag(s_list, LV_OBJ_FLAG_HIDDEN, pic); lv_obj_set_flag(s_pull_img, LV_OBJ_FLAG_HIDDEN, !pic);
    sw_apply(NULL, -406);
    gp_spring(&s_sw_y, sw_apply, pull_done_open, s_sw_y, 0, 1, DRAG_SHEET_RESPONSE, DRAG_SHEET_DAMPING);
}
static void near(int y) { for (int k = 0; k < 400 && s_sw_y < y; k++) run(5); }
static void tap(int dy) { P = (lv_point_t){ 233, 230 }; DOWN = true; run(30); P.y += dy; run(30); DOWN = false; run(40); }
#define SAY(n) printf(n " opened %d haptic %d home %d\n", OPENED, HAPTIC, HOME)
int main(void)
{
    lv_init(); lv_display_t *d = lv_display_create(466, 466); lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, shown);
    lv_indev_t *in = lv_indev_create(); lv_indev_set_type(in, LV_INDEV_TYPE_POINTER); lv_indev_set_read_cb(in, rd); lv_timer_set_period(lv_indev_get_read_timer(in), 10);
    lv_obj_t *s = lv_screen_active(); lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE); lv_obj_add_flag(s, LV_OBJ_FLAG_CLICKABLE); lv_obj_add_event_cb(s, home_cb, LV_EVENT_PRESSED, NULL);
    s_list = lv_obj_create(lv_layer_top()); lv_obj_remove_style_all(s_list); lv_obj_set_size(s_list, 466, 466); lv_obj_remove_flag(s_list, LV_OBJ_FLAG_SCROLLABLE);
    CELL = lv_obj_create(s_list); lv_obj_remove_style_all(CELL); lv_obj_set_size(CELL, 400, 104); lv_obj_set_pos(CELL, 33, 180); lv_obj_add_event_cb(CELL, tap_cb, LV_EVENT_ALL, NULL);
    s_pull_img = lv_obj_create(lv_layer_top()); lv_obj_remove_style_all(s_pull_img); lv_obj_set_size(s_pull_img, 466, 466); lv_obj_remove_flag(s_pull_img, LV_OBJ_FLAG_CLICKABLE); lv_obj_add_event_cb(s_pull_img, pull_press_cb, LV_EVENT_PRESSED, NULL);
    pull(true); for (int k = 0; k < 400 && s_pulling; k++) run(5); tap(0); SAY("rest");
    pull(true); near(-20); printf("sprung %d ", s_pulling); tap(0); SAY("near");
    pull(false); near(-20); tap(0); SAY("live");
    pull(true); near(-20); tap(40); SAY("drag");
    pull(true); run(30); tap(0); SAY("far");
    pull(true); gp_spring_stop(&s_sw_y); sw_apply(NULL, -10); tap(0); SAY("held"); s_pulling = false;
}
"""


@unittest.skipUnless(H.available(), "needs LVGL's sources")
class FirstTap(unittest.TestCase):
    def test_the_first_tap_counts_once_the_page_is_in_sight(self):
        r = dict(x.split(" ", 1) for x in H.run(SRC, H.FW / "gesture_physics.c", H.FW / "drag_logic.c").splitlines())
        one = "opened 1 haptic 1 home 0"
        self.assertEqual(r["rest"], one)                 # at once: no 250 ms more
        self.assertEqual(r["sprung"], "1 near " + one)   # in the spring's last px
        self.assertEqual(r["live"], one)                 # no room for its picture
        self.assertEqual(r["drag"], "opened 0 haptic 0 home 0")
        self.assertEqual(r["far"], "opened 0 haptic 0 home 1")   # still on its way: as before
        self.assertEqual(r["held"], "opened 0 haptic 0 home 1")  # under a finger that pulls: never


if __name__ == "__main__":
    unittest.main()
