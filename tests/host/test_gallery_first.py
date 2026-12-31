"""31 Dec: Gallery opened from the drawer with its title and empty tiles; the first thumbnail was read after the slide's picture.
gallery.c's own early reads in real LVGL with a real finger on a tile in a scrolling drawer: a tap opens it with the first page
in the picture; a scroll, a hold, a finger off the tile, a call or no room keep nothing."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

import lvgl_host as H
from test_gallery_scroll import PROG

G = (H.FW / "gallery.c").read_text()
NAV = (H.FW / "nav.c").read_text()


def cut(a, b):
    i = G.index(a)
    return G[i:G.index(b, i)]


MORE = r'''
#include "ui_slide.h"
#define MALLOC_CAP_SPIRAM 0
#define pdTRUE 1
#define pdMS_TO_TICKS(n) (n)
#undef heap_caps_free
static int out; static void heap_caps_free(void *p) { if (p) { out--; free(p); } }
static size_t largest = 900 * 1024; static size_t heap_caps_get_largest_free_block(int c) { return largest; }
static bool s_indexed = true; static bool in_call(void) { return call; } static bool storage_ready(void) { return true; }
static void card_buf_free(void) {} static void card_buf_get(void) {} static void ulTaskNotifyTake(int a, int b) {}
static void path(char *p, size_t n, uint32_t id, const char *e) { snprintf(p, n, "%u", (unsigned)id); }
static int reads, starts; static void worker_start(void) { starts++; }
static uint16_t *thumb_read(const char *p) { reads++; out++; uint16_t *b = malloc(GALLERY_THUMB_BYTES); for (int i = 0; i < 155 * 155; i++) b[i] = 0x07E0; return b; }
'''
DRIVE = r'''
static uint8_t strip[466 * 40 * 2]; static uint16_t glass[466 * 466];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) {
    int w = lv_area_get_width(a);
    for (int y = a->y1; y <= a->y2; y++) memcpy(glass + y * 466 + a->x1, p + (y - a->y1) * w * 2, w * 2);
    lv_display_flush_ready(d);
}
static lv_point_t F; static bool down; static lv_indev_t *in;
static void rd(lv_indev_t *i, lv_indev_data_t *d) { d->point = F; d->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED; }
static void ms(int n, bool worker) { for (int i = 0; i < n; i += 15) { T += 15; lv_indev_read(in); lv_timer_handler(); if (worker) early_next(); } }
static lv_obj_t *app;
static void press_cb(lv_event_t *e) { gallery_early(); }
static void click_cb(lv_event_t *e) { lv_obj_remove_flag(app, LV_OBJ_FLAG_HIDDEN); gallery_shown(); }
static void rep(const char *w) {   // the picture taken right at the open
    lv_refr_now(NULL); int n = 0;
    for (int i = 0; i < GALLERY_FIRST; i++) n += glass[(gallery_tile_y(i) + 20) * 466 + gallery_tile_x(i) + 80] == 0x07E0;
    printf("%s open %d tiles %d reads %d held %d on %d\n", w, s_on, n, reads, out, s_early_on);
}
static void shut(void) { down = false; ms(15, false); s_on = false; for (int i = 0; i < s_tiles; i++) drop_thumb(i); lv_obj_add_flag(app, LV_OBJ_FLAG_HIDDEN); ms(300, true); reads = 0; }
int main(void)
{
    lv_init(); lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(466, 466); lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, strip, NULL, sizeof(strip), LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, flush);
    in = lv_indev_create(); lv_indev_set_type(in, LV_INDEV_TYPE_POINTER); lv_indev_set_read_cb(in, rd);
    lv_obj_t *dr = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(dr); lv_obj_set_size(dr, 466, 466);
    lv_obj_t *t = lv_obj_create(dr); lv_obj_set_pos(t, 180, 180); lv_obj_set_size(t, 100, 100);
    lv_obj_t *low = lv_obj_create(dr); lv_obj_set_pos(low, 0, 900);
    lv_obj_add_event_cb(t, press_cb, LV_EVENT_PRESSED, NULL); lv_obj_add_event_cb(t, click_cb, LV_EVENT_CLICKED, NULL);
    app = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(app); lv_obj_set_size(app, 466, 466);
    lv_obj_set_style_bg_opa(app, LV_OPA_COVER, 0); lv_obj_set_style_bg_color(app, lv_color_black(), 0); lv_obj_add_flag(app, LV_OBJ_FLAG_HIDDEN);
    s_on = false; s_n = 33; for (int i = 0; i < s_n; i++) s_items[i].id = 100 - i;
    gallery_build(app); lv_refr_now(NULL); ms(300, true);
#define DOWN(n) F = (lv_point_t){ 230, 230 }; down = true; ms(n, true)
#define UP down = false; ms(15, false)
    DOWN(195); UP; rep("tap"); shut();
    DOWN(90); UP; rep("quick"); shut();
    DOWN(60); for (int i = 0; i < 6; i++) { F.y -= 8; ms(15, true); } printf("moving: "); rep("scroll"); UP; ms(300, true); rep("scrolled"); shut();
    lv_obj_scroll_to_y(dr, 0, LV_ANIM_OFF);
    DOWN(600); rep("hold"); shut();
    DOWN(60); early_drop(); rep("dropped"); shut();
    largest = 460 * 1024; DOWN(45); largest = 440 * 1024; ms(150, true); UP; rep("noroom"); shut(); largest = 900 * 1024;
    call = true; DOWN(150); rep("call"); call = false; shut();
    click_cb(NULL); rep("remote"); shut();
    printf("end held %d\n", out);
    return 0;
}
'''


@unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
class First(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        head = PROG[:PROG.index("@@CODE@@")].replace("#define heap_caps_free free", "").replace("static void early_drop(void) {} ", "")
        code = [cut("static void bind_thumb(int i, uint16_t *px)", "static void opa_exec("), H.func(G, "static void make_tiles(void)\n{"),
                cut("#define EARLY_MS ", "static void worker(void *arg)"), H.func(G, "void gallery_early(void)"),
                H.func(G, "void gallery_build(lv_obj_t *panel)"), H.func(G, "void gallery_shown(void)")]
        a, inc = H.lib()
        with tempfile.TemporaryDirectory() as t:
            Path(t, "t.c").write_text(head + MORE + "\n".join(code) + DRIVE)
            subprocess.run(["cc", "-w", "-fsanitize=address", *inc, f"-I{H.FW}", f"{t}/t.c", str(H.FW / "gallery_logic.c"), str(H.FW / "inter_semibold_26.c"),
                            str(H.FW / "inter_regular_22.c"), str(a), "-lm", "-o", f"{t}/t"], check=True)
            cls.out = subprocess.run([f"{t}/t"], check=True, capture_output=True, text=True, timeout=30).stdout
        cls.st = {m[1]: tuple(map(int, m.groups()[1:])) for m in re.finditer(r"(\w+) open (\d) tiles (\d+) reads (\d+) held (-?\d+) on (\d)", cls.out)}

    def test_a_tap_opens_with_the_first_page(self):
        self.assertEqual(self.st["tap"], (1, 9, 9, 9, 0), self.out)
        self.assertGreaterEqual(self.st["quick"][1], 5, self.out)   # what there was time for, the rest after

    def test_no_tap_keeps_nothing(self):
        for k in ("scroll", "scrolled", "hold", "dropped", "call"):
            self.assertEqual((self.st[k][0], self.st[k][3], self.st[k][4]), (0, 0, 0), k + self.out)
        self.assertLessEqual(self.st["scroll"][2], 6, self.out)     # not one more once it moves
        self.assertEqual(self.st["call"][2], 0, self.out)
        self.assertIn("end held 0", self.out)

    def test_the_slides_picture_keeps_its_room(self):
        self.assertEqual(self.st["noroom"][0], 1, self.out)
        self.assertLess(self.st["noroom"][1], 5, self.out)

    def test_opened_without_a_finger(self):
        self.assertEqual(self.st["remote"], (1, 0, 0, 0, 0), self.out)   # as before: read once it's up

    def test_wired(self):
        self.assertIn("if (i == TILE_GALLERY) lv_obj_add_event_cb(t, gallery_tile_pressed_cb, LV_EVENT_PRESSED, NULL);", NAV)
        w = H.func(G, "static void worker(void *arg)")
        self.assertIn("if (s_on && s_grid && (!indexed || !s_tiles)) make_tiles();", w)   # never made again over the ones that are in
        self.assertIn("bool more = s_on || s_early_on;", w)
        self.assertIn("early_drop();", H.func(G, "void gallery_call_room(void)"))


if __name__ == "__main__":
    unittest.main()
