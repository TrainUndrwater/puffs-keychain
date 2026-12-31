"""Brightness as Now's last cell (30 Dec): Settings' own slider, larger. The real code out of
nav.c on real LVGL with a made-up finger: what a tap, a drag and a swipe up do, that Settings and Now always say the same, how it
grows, and how it looks."""
import os
import pathlib
import unittest

import lvgl_host as H

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731

HEAD = r"""
#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "drag_logic.h"
#include "now_logic.h"
#include "icon_sun.h"
LV_FONT_DECLARE(inter_semibold_22);
typedef struct { int n; } ui_detent_t;
static void ui_detent_begin(ui_detent_t *d, int a, int b, int c) {} static void ui_detent_move(ui_detent_t *d, int a, int b, int c) {} static void ui_detent_end(void) {}
static void ui_press_own_haptic(lv_obj_t *o) {}
static void anim_clock_start(void) {} static void anim_clock_log(const char *n) {} static int s_anim_steps;
#define ESP_LOGI(...)
static void ui_meas_begin(const char *n) {} static void ui_meas_end(const char *n) {}
static void use_log(const char *f, ...) {}
static int TAUGHT; static void bright_learn_touch(int pct) { TAUGHT = pct; }
static int PANEL = -1, SENT, SAVED = -1, SAVES;
static void bsp_display_brightness_set(int v) { PANEL = v; SENT++; }
typedef int nvs_handle_t;
#define ESP_OK 0
#define NVS_READWRITE 1
static int nvs_open(const char *a, int m, nvs_handle_t *n) { return 0; } static void nvs_set_u8(nvs_handle_t n, const char *k, uint8_t v) { SAVED = v; SAVES++; } static void nvs_commit(nvs_handle_t n) {} static void nvs_close(nvs_handle_t n) {}
static int HOLD; static void now_scroll_hold(bool on) { HOLD = on; }
static bool MOVING; static bool watch_list_moving(void) { return MOVING; }
typedef void (*gp_apply_cb)(void *, int32_t); typedef void (*gp_done_cb)(void *);
static gp_apply_cb AP; static void *OB; static int TO;
static void ui_grow_spring(void *o, gp_apply_cb a, gp_done_cb d, float f, float t) { OB = o; AP = a; TO = t; }
static void gp_spring_stop(void *o) { OB = NULL; } static bool gp_spring_running(void *o) { return OB == o; }
static void land(void) { if (OB) { void *o = OB; OB = NULL; AP(o, TO); } }
static lv_obj_t *box(lv_obj_t *p, int w, int h, int r, uint32_t c) { lv_obj_t *o = lv_obj_create(p); lv_obj_remove_style_all(o); lv_obj_set_size(o, w, h); lv_obj_set_style_radius(o, r, 0); lv_obj_set_style_bg_color(o, lv_color_hex(c), 0); lv_obj_set_style_bg_opa(o, 255, 0); lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE); return o; }
"""
MAIN = r"""
static uint16_t fb[466 * 466]; static uint8_t buf[466 * 466 * 2];
static void shown(lv_display_t *d, const lv_area_t *a, uint8_t *p) { int w = lv_area_get_width(a); for (int y = a->y1; y <= a->y2; y++, p += w * 2) memcpy(fb + y * 466 + a->x1, p, w * 2); lv_display_flush_ready(d); }
static lv_point_t P; static bool DOWN; static lv_indev_t *IN;
static void rd(lv_indev_t *i, lv_indev_data_t *d) { d->point = P; d->state = DOWN ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED; }
static void at(int x, int y) { P = (lv_point_t){ x, y }; DOWN = true; lv_tick_inc(10); lv_indev_read(IN); }
static void up(void) { DOWN = false; lv_tick_inc(10); lv_indev_read(IN); }
static void drag(int x, int y, int x1, int y1) { for (int k = 0; k <= 20; k++) at(x + (x1 - x) * k / 20, y + (y1 - y) * k / 20); }
static void say(const char *w) { lv_refr_now(NULL); printf("%s: %d/%d track %d,%d %dx%d fill %d held %d saves %d\n", w, s_bright_pill.pct, s_cell.pct, (int)lv_obj_get_x(s_cell.track), (int)lv_obj_get_y(s_cell.track), (int)lv_obj_get_width(s_cell.track), (int)lv_obj_get_height(s_cell.track), (int)lv_obj_get_width(s_cell.fill), nav_bright_held(), SAVES); SAVES = 0; }
static void pic(const char *d, const char *n) { lv_obj_invalidate(lv_screen_active()); lv_refr_now(NULL); if (!*d) return; char q[300]; snprintf(q, sizeof q, "%s/%s.565", d, n); FILE *f = fopen(q, "wb"); fwrite(fb, 1, sizeof fb, f); fclose(f); }
static int steps(void)   /* the fill's round end: the same above and below its middle, its curve as tall as the cell */
{
    int bad = 0; const int h = lv_obj_get_height(s_cell.track), y0 = lv_obj_get_y(s_cell.track), x0 = lv_obj_get_x(s_cell.track), end = x0 + lv_obj_get_width(s_cell.fill), r = h / 2;
    for (int y = 2; y < h - 2; y++) {   // (its first and last rows are only soft pixels, nearly flat)
        int x = end - 1; while (x > end - r - 2 && fb[(y0 + y) * 466 + x] != 0xFFFF && fb[(y0 + y) * 466 + x] != 0xF7DE) x--;
        const float d = y + .5f - h / 2.f, in = h / 2.f - lv_sqrt32((uint32_t)((h * h / 4.f - d * d) * 256)) / 16.f;
        if (LV_ABS(end - 1 - x - in) > 2.6f) bad++;
    }
    return bad;
}
int main(int c, char **v)
{
    const char *dir = c > 1 ? v[1] : "";
    lv_init(); lv_display_t *d = lv_display_create(466, 466); lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, shown);
    IN = lv_indev_create(); lv_indev_set_type(IN, LV_INDEV_TYPE_POINTER); lv_indev_set_read_cb(IN, rd);
    lv_obj_t *scr = lv_screen_active(), *set = box(scr, 466, 60, 0, 0); lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    s_bright_pill.pct = 60; s_bright_pill.apply = bright_apply; pill_build(set, &s_bright_pill); lv_obj_update_layout(scr);
    now_place_t p[NOW_CELLS]; int n = now_rows(TOP_EVENT, true, BOTTOM_PLAYING, p) - 1; lv_obj_t *page = box(scr, 466, 466, 0, 0); lv_obj_set_style_bg_opa(page, 0, 0);
    nav_bright_cell(page, p[n].x, p[n].y - now_scroll_full(n + 1), p[n].w, p[n].h); say("made");   /* where it is with the page scrolled up */
    pic(dir, "rest"); printf("corner %d %d sun %d past %d\n", fb[292 * 466 + 58], fb[395 * 466 + 407], fb[344 * 466 + 58 + 52] != 0xFFFF, fb[344 * 466 + 390] != 0);
    at(200, 344); land(); say("touched"); pic(dir, "held-60"); printf("written %d\n", !lv_obj_has_flag(s_cg.off, LV_OBJ_FLAG_HIDDEN));
    int st = 0; for (int k = 0; k <= 1000; k += 50) { cell_grown(NULL, k); lv_obj_invalidate(lv_screen_active()); lv_refr_now(NULL); st += steps(); } printf("steps %d\n", st);
    drag(200, 344, 260, 350); say("dragged"); printf("the page held %d\n", HOLD); printf("panel %d saved %d\n", PANEL, SAVED); drag(260, 350, 380, 350); pic(dir, "held-high"); drag(380, 350, 240, 300); up(); say("let go"); land(); say("rest"); printf("panel %d saved %d Settings' fill %d\n", PANEL, SAVED, (int)lv_obj_get_width(s_bright_pill.fill));
    const int was = s_cell.pct; at(200, 344); land(); drag(200, 344, 205, 260); land(); say("swiped up"); up(); printf("same %d\n", was == s_cell.pct && SAVED == was);
    at(150, 344); drag(150, 344, 180, 305); up(); land(); printf("slanted %d\n", was == s_cell.pct);
    at(110, 344); up(); land(); say("tapped, the far left"); at(392, 344); up(); land(); say("tapped, the far right");
    at(100, 30); up(); at(233, 30); up(); say("Settings tapped"); 
    MOVING = true; int b = s_cell.pct; at(100, 344); drag(100, 344, 200, 344); up(); printf("while it moves %d\n", b == s_cell.pct && !OB); MOVING = false;
    at(200, 344); drag(200, 344, 260, 344); lv_obj_delete(page); printf("gone %d %d\n", s_cell.track == NULL, nav_bright_held()); up(); bright_apply(40, true); printf("then %d\n", s_bright_pill.pct);
    return 0;
}
"""


class Bright(unittest.TestCase):
    @unittest.skipUnless(H.available(), "no LVGL here")
    def test_the_finger(self):
        n = read("nav.c")
        a, b = n.index("#define BRIGHT_W   200"), n.index("\n#if CONFIG_PUFFS_SPEAKER\n// Speaker volume: same pill")
        out = H.run(HEAD + n[a:b] + MAIN, FW / "drag_logic.c", FW / "now_logic.c", FW / "inter_semibold_22.c", args=[os.environ.get("BRIGHT_OUT", "")])
        print(out) if os.environ.get("BRIGHT_OUT") else None
        say = dict(x.split(": ", 1) for x in out.splitlines() if ": " in x)
        self.assertEqual(say["made"], "60/60 track 58,292 350x104 fill 240 held 0 saves 0")
        self.assertIn("corner 0 0 sun 1 past 1", out)
        self.assertEqual(say["touched"], "60/60 track 53,286 360x116 fill 251 held 0 saves 0")      # grown, nothing changed yet
        self.assertIn("written 1\nsteps 0", out)   # its round end follows the cell's height, all the way as it grows (30 Dec)
        self.assertRegex(say["dragged"], r"^(\d\d)/\1 track 53,286 360x116 fill \d+ held 1 saves 0$")    # sent as it goes, saved only at the end
        self.assertIn("the page held 1", out)                                                      # sideways: the slider has it, Now's page won't scroll
        self.assertRegex(say["let go"], r"^(\d\d)/\1 .* held 0 saves 1$")
        self.assertRegex(say["rest"], r"track 58,292 350x104 .* held 0 saves 0$")
        self.assertRegex(say["swiped up"], r"track 58,292 350x104 .* held 0 saves 0$")              # it went back, and that's all
        self.assertIn("same 1\nslanted 1\n", out)
        self.assertTrue(say["tapped, the far left"].startswith("10/10 ") and say["tapped, the far right"].startswith("100/100 "), out)
        self.assertRegex(say["Settings tapped"], r"^(\d\d)/\1 ")
        self.assertIn("while it moves 1\ngone 1 0\nthen 40", out)

    def test_wired(self):
        n, w, nav = read("now.c"), read("watch.c"), read("nav.c")
        self.assertIn("nav_bright_cell(page, at[i].x, at[i].y, at[i].w, at[i].h);", H.func(n, "void now_page(lv_obj_t *list)"))   # with the page: in the pull's picture
        self.assertIn("sheet_can(true) && !nav_bright_held() && now_scroll_end()", w)                                                               # a drag on it never lifts Now
        self.assertEqual(nav.count('nvs_set_u8(n, "bright"'), 1)                                                                # one value, one place that saves it
        self.assertEqual(nav.count("static void pill_cb("), 1)


if __name__ == "__main__":
    unittest.main()
