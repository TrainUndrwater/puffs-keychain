"""Messages' glide and open, faster (22 Dec real use: "messages glide" median 24.8 fps, "messages sheet" worst 14.9).
The glide moved the whole list with a scroll begin and end every frame: each end repainted the whole screen and the chat
wrote its scroll lines (up to 600 characters) to the 115200 baud serial port, in the LVGL task. Now one begin and one
end a glide, and the chat's serial lines only for a finger's scroll. Messages opens as one picture of itself; that
picture needed one 450 KB piece of PSRAM, rarely free in a call, so it now comes in bands (ui_shot). Real LVGL."""
import re
import unittest

import lvgl_host as H

N = (H.FW / "nav.c").read_text()
M = (H.FW / "ui_motion.c").read_text()

GLIDE = r"""#include "lvgl.h"
#include <stdio.h>
#include <string.h>
#include "ui_motion.h"
static uint32_t T; static uint32_t tick(void) { return T; }
void ui_frost_motion(void) {}
void ui_meas_begin(const char *n) {} void ui_meas_end(const char *n) {}
static uint8_t fb[466 * 466 * 2];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { lv_display_flush_ready(d); }
static long inv_px; static int begins, ends, scrolls, logs;
static void inv_cb(lv_event_t *e) { const lv_area_t *a = lv_event_get_param(e); inv_px += (long)lv_area_get_width(a) * lv_area_get_height(a); }
static lv_obj_t *list;
static bool finger(void)
{
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i)) if (lv_indev_get_scroll_obj(i) == list) return true;
    return false;
}
static void scroll_cb(lv_event_t *e)   // as the chat's: the end repaints the whole screen, a finger's scroll logs
{
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_SCROLL) scrolls++;
    if (c == LV_EVENT_SCROLL_BEGIN) { begins++; if (finger()) logs++; }
    if (c == LV_EVENT_SCROLL_END) { ends++; if (finger()) logs++; lv_obj_invalidate(lv_screen_active()); }
}
static void frame(void) { T += 20; lv_timer_handler(); lv_refr_now(NULL); }
static lv_obj_t *row(int h)
{
    lv_obj_t *o = lv_obj_create(list); lv_obj_remove_style_all(o); lv_obj_set_size(o, 426, h);
    lv_obj_t *b = lv_obj_create(o); lv_obj_remove_style_all(b); lv_obj_set_size(b, 300, h - 10);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0); lv_obj_set_style_radius(b, 20, 0);
    return o;
}
static int32_t bottom_of_last(void)
{
    lv_area_t a; lv_obj_get_coords(lv_obj_get_child(list, lv_obj_get_child_count(list) - 1), &a); return a.y2;
}
int main(int argc, char **argv)
{
    int solo = argc > 1 && !strcmp(argv[1], "solo");
    lv_init(); lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(466, 466);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, fb, NULL, sizeof(fb), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(d, flush);
    lv_display_add_event_cb(d, inv_cb, LV_EVENT_INVALIDATE_AREA, NULL);
    list = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(list);
    lv_obj_set_size(list, 466, 466); lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(list, scroll_cb, LV_EVENT_ALL, NULL);
    ui_glide_watch(list, NULL);
    for (int i = 0; i < 20; i++) row(70);
    lv_obj_update_layout(list);
    lv_obj_scroll_to_y(list, LV_COORD_MAX, LV_ANIM_OFF);
    for (int i = 0; i < 3; i++) frame();
    for (int k = 0; k < 3; k++) {                       // three new messages
        ui_glide_lift(list);
        lv_obj_t *r = row(90);
        lv_obj_update_layout(list);
        lv_obj_scroll_to_y(list, LV_COORD_MAX, LV_ANIM_OFF);   // the newest in view at once (as chat_show_row)
        int32_t rest = bottom_of_last();
        begins = ends = scrolls = logs = 0;
        if (solo) ui_glide_go_newest(list, UI_MOTION_GLIDE_MS, 18); else ui_glide_go(list, UI_MOTION_GLIDE_MS);
        int frames = 0, moving = 0, mb = begins, me = ends;
        inv_px = 0;
        for (int i = 0; i < 30; i++) { frame(); frames++; if (ui_glide_off(list)) moving++; }
        printf("glide %d begins %d ends %d mid_begins %d mid_ends %d scrolls %d logs %d moving %d off %d rest %d now %d kpx %ld\n",
               k, begins, ends, mb, me, scrolls, logs, moving, (int)ui_glide_off(list), (int)rest, (int)bottom_of_last(), inv_px / 1000 / frames);
        (void)r;
    }
    return 0;
}
"""


@unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
class OneScrollEndAGlide(unittest.TestCase):
    def run_glide(self, mode=""):
        out = H.run(GLIDE, H.FW / "ui_motion.c", args=(mode,) if mode else ())
        rows = []
        for line in out.splitlines():
            w = line.split()
            rows.append({w[i]: int(w[i + 1]) for i in range(0, len(w) - 1, 2)})
        self.assertEqual(len(rows), 3, out)
        return rows

    def test_whole_list_glide_sends_one_begin_and_one_end(self):
        for g in self.run_glide():
            self.assertEqual(g["begins"], 1, g)            # was one a frame (lv_obj_scroll_by per frame)
            self.assertEqual(g["ends"], 1, g)
            self.assertEqual(g["mid_ends"], 0, g)          # none while it moves: no whole-screen repaint per frame
            self.assertGreater(g["scrolls"], 3, g)         # it still moves every frame (fog, rubber band see it)
            self.assertGreater(g["moving"], 3, g)
            self.assertEqual(g["off"], 0, g)               # and lands where it was put
            self.assertEqual(g["rest"], g["now"], g)
            self.assertEqual(g["logs"], 0, g)              # no serial lines for our own scroll

    def test_newest_only_glide_sends_no_scroll_events(self):
        for g in self.run_glide("solo"):                     # a call: only the newest row floats up
            self.assertEqual(g["begins"] + g["ends"] + g["scrolls"], 0, g)
            self.assertEqual(g["off"], 0, g)
            self.assertEqual(g["rest"], g["now"], g)

    def test_the_code(self):
        sh = M[M.index("static void shift_to(int32_t off)"):]
        sh = sh[:sh.index("\n}\n")]
        self.assertIn("lv_obj_scroll_by_raw(s_g.list, 0, d);", sh)
        self.assertNotIn("lv_obj_scroll_by(", sh)
        for f in ("static void glide_done(lv_anim_t *a)", "void ui_glide_lift(lv_obj_t *list)"):
            b = M[M.index(f):]
            self.assertIn("glide_ends();", b[:b.index("\n}\n")])


class ChatSerialLinesOnlyForAFinger(unittest.TestCase):
    def test_scroll_cb(self):
        f = N[N.index("static void chat_scroll_cb(lv_event_t *e)"):]
        f = f[:f.index("\n}\n")]
        self.assertIn("bool finger = chat_finger_scroll();", f)
        self.assertIn('LV_EVENT_SCROLL_BEGIN && finger) ESP_LOGI("nav", "chat scrolling");', f)
        self.assertIn("bool log = finger && lv_tick_elaps(said) >= 1000;", f)
        self.assertIn("lv_obj_invalidate_area(lv_screen_active(), &strip);", f)   # the bottom strip repaint at every end stays (test_chat_scroll_end)
        g = N[N.index("static bool chat_finger_scroll(void)"):]
        self.assertIn("lv_indev_get_scroll_obj(i) == s_chat_list", g[:g.index("\n}\n")])


SHOT = r"""#include "lvgl.h"
#include <stdio.h>
#include <string.h>
#include "ui_shot.h"
#include "src/draw/lv_draw_buf_private.h"
static size_t most; static int left; static lv_draw_buf_malloc_cb get;   // free memory in pieces: `left` more over `most` bytes
static void *pieces(size_t n, lv_color_format_t cf) { return most && n > most && left-- <= 0 ? NULL : get(n, cf); }
static uint32_t T; static uint32_t tick(void) { return T; }
static uint8_t fb[466 * 466 * 2];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { lv_display_flush_ready(d); }
static lv_obj_t *box(lv_obj_t *p, int x, int y, int w, int h, uint32_t c, int opa, int r)
{
    lv_obj_t *o = lv_obj_create(p); lv_obj_remove_style_all(o); lv_obj_set_pos(o, x, y); lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(c), 0); lv_obj_set_style_bg_opa(o, opa, 0); lv_obj_set_style_radius(o, r, 0);
    return o;
}
int main(void)
{
    lv_init(); lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(466, 466);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, fb, NULL, sizeof(fb), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(d, flush);
    lv_obj_t *sheet = box(lv_screen_active(), 0, 0, 466, 466, 0x000000, LV_OPA_COVER, 0);
    lv_obj_set_style_translate_y(sheet, 465, 0);                       // shown, below the screen (open_shot_take)
    lv_obj_set_style_shadow_width(sheet, 12, 0);                       // it draws past its edges: in the picture too
    lv_obj_set_style_shadow_color(sheet, lv_color_hex(0x804020), 0);
    lv_obj_t *bg = box(sheet, 0, 0, 466, 466, 0x3A2F55, LV_OPA_COVER, 0);   // an opaque backdrop: a top object per band
    lv_obj_set_style_bg_grad_color(bg, lv_color_hex(0x242E4C), 0); lv_obj_set_style_bg_grad_dir(bg, LV_GRAD_DIR_VER, 0);
    for (int i = 0; i < 7; i++) {                                     // bubbles: rounded, some see-through, with words
        lv_obj_t *b = box(sheet, i % 2 ? 120 : 20, 20 + i * 62, 320, 54, i % 2 ? 0x0A84FF : 0xFFFFFF, i % 3 ? LV_OPA_COVER : 160, 27);
        lv_obj_t *l = lv_label_create(b); lv_label_set_text(l, "Sampton: a little sun later, 9 degrees"); lv_obj_center(l);
    }
    lv_obj_t *s = box(sheet, 60, 380, 200, 60, 0x1C1C1E, 200, 30);   // a shadow: something past an object's edge
    lv_obj_set_style_shadow_width(s, 20, 0); lv_obj_set_style_shadow_opa(s, LV_OPA_50, 0);
    lv_obj_update_layout(sheet);
    lv_draw_buf_t *whole = lv_snapshot_take(sheet, LV_COLOR_FORMAT_RGB565);
    lv_draw_buf_handlers_t *hd = lv_draw_buf_get_handlers(); get = hd->buf_malloc_cb; hd->buf_malloc_cb = pieces;
    int bands[] = { 1, 2, 3, 4, 5, 8, 2 };
    for (unsigned k = 0; k < sizeof bands / sizeof bands[0]; k++) {
        ui_shot_t sh;
        if (k == 6) { most = 130 * 1024; left = 1; }   // one large piece, then only smaller ones
        if (!ui_shot_take(&sh, sheet, bands[k])) { printf("bands %d failed\n", bands[k]); continue; }
        int w = lv_area_get_width(&sh.area), h = lv_area_get_height(&sh.area), diff = 0;
        for (int y = 0; y < h; y++) {
            const uint8_t *r = ui_shot_row(&sh, y);
            if (!r || memcmp(r, whole->data + (size_t)y * whole->header.stride, (size_t)w * 2)) diff++;
        }
        printf("bands %d held %d w %d h %d whole_w %d whole_h %d rows_differ %d past_end %d\n", bands[k], sh.n, w, h,
               (int)whole->header.w, (int)whole->header.h, diff, ui_shot_row(&sh, h) != NULL);
        ui_shot_free(&sh);
    }
    printf("plan %d %d %d %d %d %d\n",
           ui_shot_bands_for(466, 466, 460 * 1024, 900 * 1024, 320 * 1024),    /* one piece holds it */
           ui_shot_bands_for(466, 466, 416 * 1024, 1064 * 1024, 320 * 1024),   /* 07:57 in a call: largest 416 KB */
           ui_shot_bands_for(466, 466, 264 * 1024, 663 * 1024, 320 * 1024),    /* 2 x 213 KB would leave 237 KB: under the floor */
           ui_shot_bands_for(466, 466, 120 * 1024, 900 * 1024, 320 * 1024),
           ui_shot_bands_for(466, 466, 416 * 1024, 600 * 1024, 320 * 1024),    /* would leave under the floor */
           ui_shot_bands_for(466, 466, 40 * 1024, 2000 * 1024, 320 * 1024));   /* pieces too small even in 8 */
    return 0;
}
"""


@unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
class PictureInBands(unittest.TestCase):
    def test_bands_are_the_same_pixels_as_one_snapshot(self):
        out = H.run(SHOT, H.FW / "ui_shot.c")
        got = [l.split() for l in out.splitlines()]
        shots = [dict(zip(l[0::2], map(int, l[1::2]))) for l in got if l[0] == "bands"]
        self.assertEqual(len(shots), 7, out)
        self.assertEqual((shots[6]["bands"], shots[6]["held"]), (2, 4), out)   # the second half didn't fit: in four, not live
        for i, s in enumerate(shots):
            if i < 6: self.assertEqual(s["held"], s["bands"], s)
            self.assertEqual((s["w"], s["h"]), (s["whole_w"], s["whole_h"]), s)
            self.assertGreater(s["w"], 466, s)              # what it draws past its edges is in it, as in lv_snapshot_take
            self.assertEqual(s["rows_differ"], 0, s)
            self.assertEqual(s["past_end"], 0, s)
        plan = [l for l in got if l[0] == "plan"][0][1:]
        self.assertEqual(list(map(int, plan)), [1, 2, 0, 4, 0, 0])

    def test_messages_opens_with_it(self):
        take = N[N.index("static void open_shot_take(void)     //"):]
        take = take[:take.index("\n}\n")]
        self.assertIn("int bands = ui_slide_bands(live_busy());", take)
        take = N[N.index("static void open_shot_make(int bands, bool closing)\n{"):]
        self.assertIn("ui_slide_take(&s_open_pic, s_chat_sheet, lv_obj_get_parent(s_chat_sheet), bands)", take)
        S = (H.FW / "ui_slide.c").read_text()      # the one way every screen's picture is taken and shown (29 Dec)
        self.assertIn("return big >= UI_SLIDE_ONE_KB * 1024 && !call ? 1", S)   # one piece when it's there (in a call: bands, floor kept)
        self.assertIn("UI_SLIDE_FLOOR_KB * 1024);", S)
        self.assertIn("ui_shot_row(&s->pic, y - o->y1 + ext)", S)
        self.assertIn("ui_slide_drop(&s_open_pic);", N)
        self.assertIn('"ui_shot.c"', (H.FW / "CMakeLists.txt").read_text())
        self.assertTrue(re.search(r"#define UI_SLIDE_FLOOR_KB 1[5-9]\d\b", (H.FW / "ui_slide.h").read_text()))


if __name__ == "__main__":
    unittest.main()
