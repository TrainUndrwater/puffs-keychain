"""28 Dec: calls in Messages fell from 40 fps (26 Dec) to 20 the day the talking bar became glass (27 Dec, 9:40 AM). Every
waveform frame over a chat that wasn't moving "changed" the glass: a pair of pixels cut by the band's right edge was kept as
its left pixel alone, the whole bar's redraw put their average back, and so on, a blur and a whole-bar redraw every 60 ms.
And a new message's own glide in a call (the newest row alone, no scroll) blurred all the way. Real LVGL, the real glass."""
import pathlib
import tempfile
import unittest

import lvgl_host as H

FROST = (H.FW / "ui_frost.c").read_text()
LOGIC = (H.FW / "ui_frost_logic.c").read_text()
MOTION = (H.FW / "ui_motion.c").read_text()
SKIP = "            if (b == a && a + 1 < g->w && !g->fresh) continue;\n"
QUIET = "        ui_frost_motion();   // the glass keeps its blur"
STUBS = r"""#pragma once
#include <stdlib.h>
#define MALLOC_CAP_SPIRAM 0
#define heap_caps_malloc(n, c) malloc(n)
#define heap_caps_free(p) free(p)
#define heap_caps_get_free_size(c) 0
#define heap_caps_get_largest_free_block(c) 0
#define ESP_LOGW(...)
#define ESP_LOGI(...)
"""
PROG = r"""
#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui_frost.h"
#include "ui_motion.h"
#include "ui_meas.h"
#include "sprites.h"
#include "ui_drain.h"
static uint32_t T; static uint32_t tick(void) { return T; }
bool sprites_face_frame_waiting(void) { return false; } bool sprites_face_refresh(void) { return false; }
void ui_meas_begin(const char *n) {} void ui_meas_end(const char *n) {}
bool ui_layer_drain(lv_layer_t *l, const char *w) { while (l->draw_task_head) { lv_draw_dispatch_wait_for_request(); lv_draw_dispatch(); } return true; }
static uint16_t scr[466 * 466], buf[466 * 40]; static int64_t px;
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) {
    int w = lv_area_get_width(a); px += w * lv_area_get_height(a);
    for (int y = a->y1; y <= a->y2; y++) memcpy(scr + y * 466 + a->x1, p + (y - a->y1) * lv_draw_buf_width_to_stride(w, LV_COLOR_FORMAT_RGB565), w * 2);
    lv_display_flush_ready(d); }
static void even(lv_event_t *e) { lv_area_t *a = lv_event_get_param(e); a->x1 &= ~1; a->y1 &= ~1; a->x2 |= 1; a->y2 |= 1; }   // the panel's
static void step(int ms) { T += ms; lv_timer_handler(); }
static unsigned sum(void) { unsigned h = 0; for (int i = 0; i < 466 * 466; i++) h = h * 31 + scr[i]; return h; }
int main(void) {
    lv_init(); lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(466, 466); lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, buf, NULL, sizeof(buf), LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, flush);
    lv_display_add_event_cb(d, even, LV_EVENT_INVALIDATE_AREA, NULL);
    lv_obj_t *list = lv_obj_create(lv_screen_active()); lv_obj_set_size(list, 466, 466); lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_bg_color(list, lv_color_hex(0x101020), 0); lv_obj_set_style_bg_grad_color(list, lv_color_hex(0x402060), 0); lv_obj_set_style_bg_grad_dir(list, LV_GRAD_DIR_HOR, 0);
    for (int i = 0; i < 40; i++) { lv_obj_t *l = lv_label_create(list); lv_label_set_text_fmt(l, "Row %d of a chat, the words right across it %d", i, i * 7919); lv_obj_set_style_text_font(l, &lv_font_montserrat_22, 0); }
    lv_obj_scroll_to_y(list, 40, LV_ANIM_OFF);
    lv_obj_t *bar = ui_frost_bar(lv_layer_top(), 51, 312, 364, 84, &ui_frost_clear);
    for (int i = 0; i < 30; i++) step(20);
    lv_area_t band = { 80, 326, 325, 381 };   // the waveform's
    unsigned s0 = sum(); uint32_t b0 = ui_frost_blurs(); px = 0;
    for (int i = 0; i < 150; i++) { lv_obj_invalidate_area(bar, &band); step(20); }   // 3 s of it, the chat still
    printf("still: blurs %u, %d kpx, same picture %d\n", (unsigned)(ui_frost_blurs() - b0), (int)(px / 1000), sum() == s0);
    // the chat moves under it: the glass still catches up
    lv_obj_scroll_to_y(list, 95, LV_ANIM_OFF); b0 = ui_frost_blurs(); for (int i = 0; i < 30; i++) step(20);
    unsigned moved = sum(); lv_obj_invalidate(lv_screen_active()); for (int i = 0; i < 30; i++) step(20);
    printf("moved: blurred %d, settled %d, picture %u\n", ui_frost_blurs() > b0, sum() == moved, moved);
    // a call's newest message glides in alone
    ui_glide_watch(list, NULL); lv_obj_scroll_to_y(list, LV_COORD_MAX, LV_ANIM_OFF); for (int i = 0; i < 30; i++) step(20);
    lv_obj_t *l = lv_label_create(list); lv_label_set_text(l, "The newest words"); lv_obj_scroll_to_y(list, LV_COORD_MAX, LV_ANIM_OFF); ui_glide_lift(list); b0 = ui_frost_blurs(); ui_glide_go_newest(list, 350, 60);
    int during = 0; for (int i = 0; i < 40; i++) { step(20); if (ui_glide_off(list)) during = ui_frost_blurs() - b0; }
    printf("glide: went %d, blurs meanwhile %d, after %d\n", ui_glide_off(list) == 0, during, (int)(ui_frost_blurs() - b0));
    // the shared mic over a picture that changes 5 times a second (a Gallery drawing playing, 29 Dec): one whole blur, kept
    lv_obj_t *mv = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(mv); lv_obj_set_size(mv, 466, 466); lv_obj_set_style_bg_opa(mv, LV_OPA_COVER, 0);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_HIDDEN);
    static const lv_image_dsc_t none = { .header.magic = LV_IMAGE_HEADER_MAGIC, .header.cf = LV_COLOR_FORMAT_A8, .header.w = 1, .header.h = 1, .header.stride = 1, .data_size = 1, .data = (const uint8_t *)"" };
    lv_obj_t *mic = ui_frost_button(lv_layer_top(), 84, 373, 354, &none, &ui_frost_clear); lv_obj_remove_flag(mic, LV_OBJ_FLAG_HIDDEN);
    for (int k = 0; k < 2; k++) {
        ui_frost_once(mic, k); b0 = ui_frost_blurs(); unsigned mid = 0; int same = 1, late = 0;
        for (int i = 0; i < 200; i++) { if (i % 10 == 0) lv_obj_set_style_bg_color(mv, lv_color_hex(i % 20 ? 0x20A040 : 0xC04020), 0);
            step(20); if (i == 40) { mid = scr[354 * 466 + 350]; late = ui_frost_blurs(); } if (i > 40 && scr[354 * 466 + 350] != mid) same = 0; }
        printf("moving %s: blurs %d, later %d, same glass %d\n", k ? "once" : "as before", (int)(ui_frost_blurs() - b0), (int)(ui_frost_blurs() - late), same); }
    ui_frost_once(mic, false); lv_obj_set_style_bg_color(mv, lv_color_hex(0x0000FF), 0); b0 = ui_frost_blurs(); for (int i = 0; i < 10; i++) step(20);
    printf("home again: blurred %d\n", ui_frost_blurs() > b0);
    return 0; }
"""


def out(logic, motion):
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        for n in ("esp_heap_caps.h", "esp_log.h"):
            (t / n).write_text(STUBS)
        (t / "logic.c").write_text(logic)
        (t / "motion.c").write_text(motion)
        return H.run(PROG, f"-I{t}", H.FW / "ui_frost.c", t / "logic.c", t / "motion.c")


@unittest.skipUnless(H.available(), "LVGL's source isn't here")
class Still(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        assert SKIP in LOGIC and QUIET in MOTION
        cls.new = out(LOGIC, MOTION)
        cls.old = out(LOGIC.replace(SKIP, ""), "\n".join(x for x in MOTION.split("\n") if not x.startswith(QUIET)))

    def test_no_blur_over_a_still_chat(self):
        self.assertRegex(self.new, r"still: blurs 0, \d+ kpx, same picture 1")
        self.assertRegex(self.old, r"still: blurs [1-9]\d")   # what it was

    def test_the_glass_still_follows_the_chat_same_pixels(self):
        line = lambda o: next(x for x in o.splitlines() if x.startswith("moved:"))
        self.assertIn("blurred 1, settled 1", line(self.new))
        self.assertEqual(line(self.new), line(self.old))

    def test_a_new_message_glides_without_blurs(self):
        self.assertRegex(self.new, r"glide: went 1, blurs meanwhile 0, after [12]\n")
        self.assertRegex(self.old, r"glide: went 1, blurs meanwhile [1-9]")

    def test_over_a_moving_drawing_one_blur(self):
        self.assertRegex(self.new, r"moving as before: blurs \d\d, later [1-9]\d*, same glass 0")
        self.assertRegex(self.new, r"moving once: blurs [12], later 0, same glass 1")
        self.assertIn("home again: blurred 1", self.new)

    def test_only_the_pills_box_is_asked_for_in_messages_too(self):
        v = (H.FW / "voicechat.c").read_text()
        step = H.func(v, "static void strip_step(")
        self.assertIn("render_strip_at(now, true);", step[:step.index("switch (")])


if __name__ == "__main__":
    unittest.main()
