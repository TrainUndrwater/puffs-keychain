"""Rows glide to their new places on the voice message's own curve (owner, 20 Dec 7:17 PM: "the same way that an audio
form becomes a messages bubble, whenever messages move up, can they also do a slide up animation"; 7:18 PM "ditto for
alerts ... just a standard library motion curve"). The real ui_motion.c, run frame by frame in real LVGL."""
import re
import unittest

import lvgl_host as H

read = lambda f: (H.FW / f).read_text()

PROG = '''#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "ui_motion.h"
static uint32_t T; static uint32_t tick(void) { return T; }
void ui_meas_begin(const char *n) { printf("begin %s\\n", n); }
void ui_meas_end(const char *n) { printf("end %s\\n", n); }
static uint8_t fb[466 * 466 * 2];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { lv_display_flush_ready(d); }
static lv_obj_t *L, *R[12];
static int y(lv_obj_t *o) { lv_area_t a; lv_obj_get_coords(o, &a); return a.y1; }
static void frame(void) { T += 20; lv_timer_handler(); lv_refr_now(NULL); }
static lv_obj_t *row(int h) { lv_obj_t *o = lv_obj_create(L); lv_obj_remove_style_all(o); lv_obj_set_size(o, 300, h);
    lv_obj_set_style_margin_bottom(o, 10, 0); return o; }
static void list(void) { L = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(L); lv_obj_set_size(L, 466, 466);
    lv_obj_set_flex_flow(L, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(L, 0, 0); }
static void newest(void) { ui_glide_lift(L); lv_obj_update_layout(L); lv_obj_scroll_by(L, 0, -lv_obj_get_scroll_bottom(L), LV_ANIM_OFF); }
static int32_t drawn; static void dirty(lv_event_t *e) { drawn += lv_area_get_size(lv_event_get_param(e)); }
static void solo(int ms) { newest(); ui_glide_go_newest(L, ms, 18); }
static void grow(int h) { R[8] = row(h); newest(); ui_glide_go(L, UI_MOTION_GLIDE_MS); }
static int rested; static void at_rest(void) { rested++; }
static void gone(lv_obj_t *s) { lv_obj_delete_async(s); printf("gone\\n"); }
int main(int argc, char **argv)
{
    lv_init(); lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(466, 466);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, fb, NULL, sizeof(fb), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(d, flush);
    list();
    for (int i = 0; i < 8; i++) R[i] = row(90);
    char m = argv[1][0];
    if (m == 'n' || m == 'd') {   // a live call: a new bubble, only it floats
        ui_glide_watch(L, at_rest);
        newest(); frame(); frame();
        printf("old %d\\n", y(R[7]));
        R[8] = row(60); solo(UI_MOTION_GLIDE_MS); lv_obj_update_layout(L);
        printf("off %d\\n", (int)ui_glide_off(L));
        lv_display_add_event_cb(d, dirty, LV_EVENT_INVALIDATE_AREA, NULL);
        for (int i = 0; i < 30; i++) {
            if (m == 'd' && i == 8) {   // deleted mid-float, as the typing dots are, and another comes
                lv_obj_delete(R[8]); frame(); R[8] = row(60); solo(UI_MOTION_GLIDE_MS); lv_obj_update_layout(L);
            }
            printf("y %d\\nolder %d\\n", y(R[8]), y(R[7]));
            drawn = 0; frame();
            if (i > 1 && !(m == 'd')) printf("px %d\\n", (int)drawn);
        }
        printf("rest %d %d %d %d\\n", y(R[8]), (int)lv_obj_get_scroll_bottom(L), rested, (int)ui_glide_off(L));
    } else if (m != 'a' && m != 'b') {
        ui_glide_watch(L, at_rest);
        newest(); frame(); frame();
        printf("y %d\\n", y(R[7]));
        if (m == 'f') ui_glide_forget(L);
        grow(60);
        printf("off %d\\n", (int)ui_glide_off(L));
        for (int i = 0; i < 30; i++) {
            printf("y %d\\n", y(R[7]));
            if (m == 'm' && i == 8) { grow(40); printf("y %d\\n", y(R[7])); }
            frame();
        }
        printf("rest %d %d %d\\n", y(R[7]), (int)lv_obj_get_scroll_bottom(L), rested);
    } else {
        frame();
        lv_obj_scroll_by(L, 0, -100, LV_ANIM_OFF);
        frame();
        int before = y(R[4]), above = y(R[1]);
        ui_rows_mark(L);
        lv_obj_add_flag(R[2], LV_OBJ_FLAG_HIDDEN);
        ui_rows_go(L, R[2], UI_MOTION_GLIDE_MS, "alerts glide", gone);
        lv_obj_update_layout(L);
        printf("y %d\\n", before);
        for (int i = 0; i < 30; i++) {
            printf("y %d\\n", y(R[4]));
            if (m == 'b' && i == 8) {   // the next one swiped while they still slide
                ui_rows_mark(L); lv_obj_add_flag(R[3], LV_OBJ_FLAG_HIDDEN);
                ui_rows_go(L, R[3], UI_MOTION_GLIDE_MS, "alerts glide", gone);
                lv_obj_update_layout(L); printf("y %d\\n", y(R[4]));
            }
            frame();
        }
        printf("rest %d %d\\n", before - y(R[4]), above - y(R[1]));
        printf("rows %d\\n", (int)lv_obj_get_child_count(L));
    }
    return 0;
}
'''


@unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
class Glide(unittest.TestCase):
    def go(self, mode):
        out = H.run(PROG, H.FW / "ui_motion.c", args=(mode,)).splitlines()
        return [int(l.split()[1]) for l in out if l.startswith("y ")], out

    def smooth(self, ys, most):
        steps = [a - b for a, b in zip(ys, ys[1:])]
        self.assertGreaterEqual(min(steps), 0, ys)       # only ever up
        self.assertLessEqual(max(steps), most, ys)       # and never in one jump

    def test_messages_slide_up_from_where_they_were(self):
        ys, out = self.go("g")
        self.assertEqual(ys[0], ys[1])                   # nothing moves as the new bubble comes
        self.assertEqual(ys[1] - ys[-1], 70)             # then up by its height and gap
        self.smooth(ys, 14)
        self.assertEqual(out[-1].split()[2:], ["0", "1"])   # at rest right at the end, told once
        self.assertEqual([l for l in out if "glide" in l], ["begin messages glide", "end messages glide"])

    def test_a_second_line_mid_glide_never_jumps_or_stalls(self):
        ys, out = self.go("m")
        self.smooth(ys, 16)
        self.assertEqual(ys[1] - ys[-1], 120)
        self.assertGreater(ys[10] - ys[12], 4)           # it carries its speed on: no stop as the line comes
        self.assertEqual(out[-1].split()[2:], ["0", "1"])

    def test_opening_is_not_a_move(self):
        ys, out = self.go("f")
        self.assertIn("off 0", out)
        self.assertEqual(len(set(ys[1:])), 1)

    def test_in_a_call_only_the_newest_floats(self):
        ys, out = self.go("n")
        num = lambda k: [int(l.split()[1]) for l in out if l.startswith(k + " ")]  # noqa: E731
        self.assertEqual(num("off"), [18])
        self.assertEqual(set(num("older")), {num("old")[0] - 70})    # there at once, and still
        self.assertEqual(ys[0] - ys[-1], 18)
        self.assertEqual(ys[-1] - num("older")[-1], 100)             # at rest: right under the one before it
        self.smooth(ys, 5)
        self.assertLess(max(num("px")), 466 * 466 // 3)              # one bubble's band, never the whole screen
        self.assertGreater(max(num("px")), 0)
        self.assertEqual(out[-1].split()[2:], ["0", "1", "0"])

    def test_the_floating_one_can_be_deleted(self):
        ys, out = self.go("d")
        self.assertEqual(out[-1].split()[2:], ["0", "1", "0"])
        self.assertEqual(ys[-1] - int([l for l in out if l.startswith("older ")][-1].split()[1]), 100)

    def test_alerts_close_up(self):
        ys, out = self.go("a")
        self.assertEqual(ys[0], ys[1])                   # laid out anew, drawn where they were
        self.smooth(ys, 20)
        rest = next(l for l in out if l.startswith("rest")).split()
        self.assertEqual(rest[1:], ["100", "0"])         # the ones below up by a card and its gap, the ones above still
        self.assertIn("rows 7", out)                     # and the swiped one is gone

    def test_two_swiped_in_a_row(self):
        ys, out = self.go("b")
        self.assertEqual(ys[9], ys[10])                  # the second swipe takes over from where the cards are
        self.smooth(ys, 32)
        self.assertIn("rest 200 0", out)
        self.assertIn("rows 6", out)
        self.assertEqual(out.count("gone"), 2)


class OneCurve(unittest.TestCase):
    def test_shared(self):
        self.assertIn("return ui_motion_ease(t);", read("voicechat_logic.c"))
        self.assertIn("#define VC_SEND_MS   UI_MOTION_FOLD_MS", read("voicechat.c"))
        n, w = read("nav.c"), read("watch.c")
        self.assertIn("ui_glide_watch(s_chat_list, glide_rest);", n)
        self.assertIn("LV_INDEV_STATE_PRESSED) return;", n[n.index("static void glide_rest(void)\n{"):][:300])
        self.assertIn("if (!ms || !chat_fully_out() || (voicechat_moving() && !live_busy())) return;", n)
        self.assertIn("if (s_live_call) ui_glide_go_newest(s_chat_list, ms, LIVE_FLOAT_PX);", n)
        self.assertIn("else ui_glide_go(s_chat_list, ms);", n)
        self.assertIn("- nav_chat_glide_off();", read("voicechat.c"))   # the bubble lands where it will rest
        gone = w[w.index("static void card_gone("):]
        gone = gone[:gone.index("\n}\n")]
        self.assertIn('ui_rows_go(list, slot, UI_MOTION_GLIDE_MS, "alerts glide", slot_gone);', gone)
        self.assertNotIn("lv_anim_path", gone)
        self.assertRegex(read("CMakeLists.txt"), r'"ui_motion\.c"')

    def test_nothing_glides_under_the_strip_or_its_fold(self):
        # 20 Dec 7:33 PM: Messages gliding under the voice message's fold took it from 26 to 15 fps
        n = read("nav.c")
        self.assertIn("void nav_chat_newest(void) { bsp_display_lock(-1); scroll_newest_ms(0);", n)
        self.assertIn("chat_card_mid(s_fold_stay)) scroll_newest_ms(0);", n)
        self.assertIn("bool voicechat_moving(void) { return s_phase != VC_IDLE; }", read("voicechat.c"))

    def test_scrolled_back_is_left_alone(self):
        f = read("nav.c")
        f = f[f.index("static void follow(void)\n{"):]
        self.assertIn("lv_obj_get_scroll_bottom(s_chat_list) - ui_glide_off(s_chat_list) < 80", f[:f.index("\n}\n")])


if __name__ == "__main__":
    unittest.main()
