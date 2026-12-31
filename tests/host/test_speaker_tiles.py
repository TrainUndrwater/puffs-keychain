"""The Speakers sheet, a tile a room (30 Dec): what a tap, a hold and a scroll ask for, one job a touch, the
order, and how it looks. Made-up rooms only: nothing here can reach a speaker. Real LVGL, a made-up finger and the real fonts."""
import os
import pathlib
import re
import unittest

import lvgl_host as H

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731

STUBS = r"""
#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#define EXT_RAM_BSS_ATTR
#define MALLOC_CAP_SPIRAM 1
#define heap_caps_get_free_size(c) (1200 * 1024)
static int64_t US;
static int64_t esp_timer_get_time(void) { return US; }
static bool live_busy(void) { return false; }
typedef void (*gp_apply_cb)(void *, int32_t);
typedef void (*gp_done_cb)(void *);
static gp_apply_cb AP; static gp_done_cb DN; static void *OB; static int TO;
static void gp_spring(void *o, gp_apply_cb a, gp_done_cb d, float f, float t, float v, float r, float z) { OB = o; AP = a; DN = d; TO = t; a(o, f); }
static void gp_spring_leaves(void *o) {}
static void gp_spring_stop(void *o) { OB = NULL; }
static bool gp_spring_running(void *o) { return OB == o; }
static void land(void) { void *o = OB; if (!o) return; AP(o, TO); OB = NULL; DN(o); }
typedef struct { lv_obj_t *box; uint32_t c[3]; } ui_backdrop_t;
static int TINTS;
static lv_obj_t *ui_backdrop_create(ui_backdrop_t *b, lv_obj_t *p, int w) { lv_obj_t *o = b->box = lv_obj_create(p); lv_obj_remove_style_all(o); lv_obj_set_size(o, w, 466); lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE); return o; }
static bool ui_backdrop_set(ui_backdrop_t *b, uint32_t a, uint32_t r, uint32_t d, size_t f) { TINTS += b->c[0] != a; b->c[0] = a; lv_obj_set_style_bg_color(b->box, lv_color_hex(a), 0); lv_obj_set_style_bg_grad_color(b->box, lv_color_hex(d), 0); lv_obj_set_style_bg_grad_dir(b->box, LV_GRAD_DIR_VER, 0); lv_obj_set_style_bg_opa(b->box, 255, 0); return true; }
static void ui_backdrop_free(ui_backdrop_t *b) {}
static void ui_scroll_rubber(lv_obj_t *o) { lv_obj_add_flag(o, LV_OBJ_FLAG_SCROLL_ELASTIC); }
static void ui_meas_begin(const char *n) {} static void ui_meas_end(const char *n) {} static void ui_meas_tag(const char *a, const char *b) {} static void ui_meas_scroll(lv_obj_t *l, const char *n) {} static void ui_cache_list(lv_obj_t *l) {} static void ui_cache_only(lv_obj_t *l, bool on) {}
static bool cam_quiet_now(void) { return false; } static bool audio_incognito(void) { return false; }
static int TICKS; static bool haptic_click(const char *n, bool s) { TICKS++; return true; }
static void ui_press_cancel(void) {}
static int BUZZ, GREW, DROPPED, RELEASED, LOOKS; static lv_obj_t *GROWN;
static void ui_grow_press(lv_obj_t *o) { GROWN = o; GREW++; } static void ui_grow_drop(void) { if (GROWN) DROPPED++; GROWN = NULL; } static float GIVE = -1; static void ui_grow_give(float e) { GIVE = e; } static void ui_grow_release(void) { if (GROWN) RELEASED++; } static void ui_grow_look(lv_obj_t *o) { if (o == GROWN) LOOKS++; }
/* the shared push (press_force.c): armed or not, and what it does as one pops */
#include "press_force.h"
static struct { lv_obj_t *o; const press_kind_t *k; } ARM[64];
void press_force_arm(lv_obj_t *o, const press_kind_t *t) { for (int i = 0; i < 64; i++) if (!ARM[i].o) { ARM[i].o = o; ARM[i].k = t; return; } }
void press_force_disarm(lv_obj_t *o) { for (int i = 0; i < 64; i++) if (ARM[i].o == o) ARM[i].o = NULL; }
static bool pop(lv_obj_t *o) { for (int i = 0; i < 64; i++) if (ARM[i].o == o) { BUZZ++; lv_indev_wait_release(lv_indev_get_next(NULL)); if (lv_obj_send_event(o, LV_EVENT_PRESS_LOST, NULL) == LV_RESULT_OK) ARM[i].k->then(o, 1); return true; } return false; }
typedef struct { int dir, frac; bool (*can)(lv_point_t); void (*begin)(void); void (*move)(int32_t); void (*end)(bool, float); int slack; } ui_sheet_pull_t;
#define UI_SHEET_DOWN 1
#define UI_SHEET_RESPONSE 0.4f
#define UI_SHEET_DAMPING 0.9f
static const ui_sheet_pull_t *SP;
static void ui_sheet_pull_add(const ui_sheet_pull_t *s) { SP = s; }
typedef struct { lv_obj_t *over; } ui_slide_t;
#define UI_SLIDE_FLOOR_KB 320
static int PICS;
static int ui_slide_bands(bool c) { return 1; }
static bool ui_slide_take(ui_slide_t *s, lv_obj_t *a, lv_obj_t *b, int n) { PICS++; return true; }
static void ui_slide_drop(ui_slide_t *s) {}
static void use_log(const char *f, ...) {}
"""
MAIN = r"""
static uint16_t fb[466 * 466];
static uint8_t buf[466 * 466 * 2];
static void shown(lv_display_t *d, const lv_area_t *a, uint8_t *p) { int w = lv_area_get_width(a); for (int y = a->y1; y <= a->y2; y++, p += w * 2) memcpy(fb + y * 466 + a->x1, p, w * 2); lv_display_flush_ready(d); }
static lv_point_t P; static bool DOWN;
static void finger(lv_indev_t *i, lv_indev_data_t *d) { d->point = P; d->state = DOWN ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED; }
static void go(int ms) { for (int k = 0; k < ms; k += 10) { US += 10000; lv_tick_inc(10); lv_timer_handler(); } }
static void touch(int x, int y, int x1, int y1, int ms) { P = (lv_point_t){ x, y }; DOWN = true; go(30); for (int k = 0; k <= ms; k += 10) { P = (lv_point_t){ x + (x1 - x) * k / (ms ? ms : 1), y + (y1 - y) * k / (ms ? ms : 1) }; go(10); } DOWN = false; go(60); }
static char LOG[400]; static bool LAST;
static bool join(const char *n, bool in) { snprintf(LOG + strlen(LOG), 400 - strlen(LOG), "[%s %s]", in ? "in" : "out", n); return LAST ? true : in; }
static void take(const char *n) { snprintf(LOG + strlen(LOG), 400 - strlen(LOG), "[take %s]", n); }
static int V_FIRST = -1, V_LAST, V_N, V_MAX, V_ENDS; static char V_WHO[40];
static void vol(const char *room, int v, int from, bool last) { if (V_FIRST < 0) { V_FIRST = from; V_MAX = v; } V_LAST = v; V_N++; V_ENDS += last; if (v > V_MAX) V_MAX = v; snprintf(V_WHO, 40, "%s", *room ? room : "all"); }
static const st_ask_t ASK = { join, take, vol };
static void heard(const char *what) { printf("VOL %s: %s %d>%d ends %d ticks %d bar %d fills", what, V_N ? V_WHO : "-", V_FIRST, V_LAST, V_ENDS, TICKS, s_bar.vol); for (int i = 0; i < 10; i++) printf(" %d", s_t[i].f.w); printf(" vols"); for (int i = 0; i < 10; i++) printf(" %d", s_t[i].r.vol); printf(" asked [%s] scroll %d y %d\n", LOG, (int)lv_obj_get_scroll_y(s_list), (int)s_y); V_FIRST = -1; V_N = V_ENDS = TICKS = 0; LOG[0] = 0; }
static void say(const char *what) { printf("%s: %s up %d y %d buzz %d\n", what, LOG, speaker_tiles_up(), (int)s_y, BUZZ); LOG[0] = 0; BUZZ = 0; }
static const char *dir = "";
static void pic(const char *n) { lv_obj_invalidate(lv_screen_active()); lv_refr_now(NULL); if (!*dir) return; char q[300]; snprintf(q, sizeof q, "%s/%s.565", dir, n); FILE *f = fopen(q, "wb"); fwrite(fb, 1, sizeof fb, f); fclose(f); }
static const st_room_t R[] = { { "Kitchen", "", ST_IN, false, 24, 45 }, { "Living Room", "", ST_IN, false, 12, 45 }, { "Upstairs Reading Room", "", ST_QUIET, false, 0, 45 }, { "Den", "", ST_QUIET, false, 0, 60 }, { "Patio", "", ST_QUIET, false, 0, 45 }, { "Garage", "", ST_QUIET, false, 0, 45 }, { "Workshop", "", ST_QUIET, false, 0, 45 },
    { "The Very Large Sunroom by the Garden", "", ST_QUIET }, { "Basement", "Playing the TV", ST_OTHER, true }, { "Guest Room", "Playing Morning Jazz with a long name", ST_OTHER } };
static const uint32_t COL[3] = { 0xA0603C, 0x7C4A78, 0x2E5A78 };
static void again(void) { speaker_tiles_close(false); memset(ARM, 0, sizeof ARM); speaker_tiles_group(18, 60); speaker_tiles_open(lv_screen_active(), COL, R, 10, &ASK); land(); go(50); LOG[0] = 0; }
int main(int c, char **v)
{
    if (c > 1) dir = v[1];
    lv_init(); lv_display_t *d = lv_display_create(466, 466); lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, shown);
    lv_indev_t *in = lv_indev_create(); lv_indev_set_type(in, LV_INDEV_TYPE_POINTER); lv_indev_set_read_cb(in, finger); lv_timer_set_period(lv_indev_get_read_timer(in), 10);
    speaker_tiles_group(18, 60); speaker_tiles_open(lv_screen_active(), COL, R, 10, &ASK);
    printf("made before it moves: %d rooms, %d tiles, y %d, pictures %d, wait %d\n", s_n, (int)lv_obj_get_child_count(s_list) - 1, (int)s_y, PICS, s_wait != NULL);
    touch(120, 120, 120, 120, 50); say("a tap as it slides");
    land(); go(50); pic("tiles-top");
    for (int i = 0; i < 10; i++) { lv_area_t a; lv_obj_get_coords(s_t[i].box, &a); lv_point_t z; const lv_font_t *f = lv_obj_get_style_text_font(s_t[i].name, 0); lv_text_get_size(&z, lv_label_get_text(s_t[i].name), f, 0, LINE_H - lv_font_get_line_height(f), lv_obj_get_width(s_t[i].name), 0);
        printf("tile %d %d %dx%d bg %d ink %06x lines %d [%s] [%s] image %d\n", (int)a.x1, (int)a.y1, (int)lv_area_get_width(&a), (int)lv_area_get_height(&a), lv_obj_get_style_bg_opa(s_t[i].box, 0), (unsigned)lv_color_to_u32(lv_obj_get_style_text_color(s_t[i].name, 0)) & 0xFFFFFF, (int)(z.y + 8) / LINE_H, lv_label_get_text(s_t[i].name), lv_label_get_text(s_t[i].line), lv_obj_check_type(s_t[i].icon, &lv_image_class)); }
    touch(330, 230, 330, 230, 80); say("tap, a quiet room"); printf("now %d\n", s_t[3].r.state);
    touch(330, 230, 330, 230, 80); say("tap it again");
    touch(330, 230, 337, 236, 80); say("a tap that shook"); again();
    touch(330, 230, 339, 230, 80); say("9 px sideways");
    LAST = true; touch(120, 120, 120, 120, 80); say("the last room"); printf("now %d\n", s_t[0].r.state); LAST = false;
    touch(120, 120, 120, 120, 3000); say("rested, in the music"); printf("pops there %d\n", pop(s_t[0].box));
    GREW = RELEASED = LOOKS = DROPPED = 0; GROWN = NULL; touch(330, 230, 330, 230, 3000); say("rested, a quiet room"); printf("grew %d back %d\n", GREW, RELEASED);
    GREW = RELEASED = LOOKS = 0; touch(330, 230, 330, 230, 150); say("a slow tap"); printf("grew %d back %d new look %d\n", GREW, RELEASED, LOOKS); again();
    P = (lv_point_t){ 330, 230 }; DOWN = true; go(700); printf("popped %d\n", pop(s_t[3].box)); say("pushed, a quiet room"); land(); go(600); DOWN = false; go(60); say("and let go"); again();
    GREW = 0; touch(233, 400, 233, 200, 200); go(900); say("a scroll"); printf("grew %d\n", GREW); printf("can pull %d\n", SP->can(P));
    int left = lv_obj_get_scroll_bottom(s_list); lv_obj_scroll_to_y(s_list, lv_obj_get_scroll_y(s_list) + left, LV_ANIM_OFF); go(50); lv_area_t a; lv_obj_get_coords(s_t[9].box, &a); printf("end: under the last row %d\n", 466 - (int)a.y2 - 1); pic("tiles-end");
    touch(120, a.y1 + 50, 120, a.y1 + 50, 80); say("tap, the TV"); land(); printf("up %d kept %d\n", speaker_tiles_up(), s_n); again();
    lv_obj_scroll_to_y(s_list, 9999, LV_ANIM_OFF); go(50); lv_obj_get_coords(s_t[9].box, &a); P = (lv_point_t){ 330, a.y1 + 50 }; DOWN = true; go(700); pop(s_t[9].box); say("pushed, other music"); DOWN = false; go(60); land(); again();
    printf("tints %d\n", TINTS);
    st_room_t q[10]; memcpy(q, R, sizeof q); q[5].state = ST_IN; q[0].state = ST_QUIET; st_room_t x = q[0]; q[0] = q[5]; q[5] = x;    /* told in another order */
    speaker_tiles_set(q, 10); printf("order kept %d, garage %d kitchen %d\n", !strcmp(s_t[0].r.name, "Kitchen"), s_t[5].r.state, s_t[0].r.state);
    printf("can pull %d\n", SP->can(P)); SP->begin(); SP->move(200); touch(120, 120, 120, 120, 50); say("a tap in a pull"); SP->end(false, 0); land(); say("sprang back"); SP->begin(); SP->move(300); SP->end(true, 1); land(); say("pulled down"); printf("rooms %d\n", s_n);
    speaker_tiles_open(lv_screen_active(), COL, R, 0, &ASK); land(); printf("empty: wait %d\n", s_wait != NULL); speaker_tiles_set(R, 10); printf("then %d wait %d\n", s_n, s_wait != NULL);
    /* the volume */
    again(); heard("start");
    touch(120, 160, 200, 170, 200); heard("tile sideways");                  /* 80 px right on the Kitchen */
    again(); touch(120, 160, 40, 160, 60); heard("tile down fast");
    again(); touch(100, 160, 226, 160, 3000); heard("tile slow and far");
    again(); touch(120, 160, 145, 185, 100); heard("diagonal");
    again(); touch(120, 160, 124, 156, 60); heard("tap that shook");
    again(); touch(330, 270, 250, 270, 100); heard("sideways, a quiet room");
    again(); touch(120, 300, 120, 200, 150); go(900); heard("up, on a tile");
    again(); touch(120, 160, 128, 200, 100); land(); heard("a short pull on a tile");
    again(); touch(200, 70, 260, 70, 2500); heard("bar right");
    again(); touch(260, 70, 60, 72, 100); heard("bar to nothing");
    again(); touch(330, 270, 330, 270, 80); heard("a room joins"); pic("tiles-joined");
    /* held: the room's name in the bar's place, also scrolled; Cinema-like limits; one at 0, one full, one past its limit */
    { st_room_t h[10]; memcpy(h, R, sizeof h); h[0].vol = 45; h[1].vol = 0; h[2].state = ST_IN; h[2].vol = 23; h[3].state = ST_IN; h[3].vol = 30; h[4].state = ST_IN; h[4].vol = 70; h[5].state = ST_IN; h[5].vol = 9;
      again(); speaker_tiles_set(h, 10); speaker_tiles_group(30, 60); go(50); heard("six"); pic("tiles-six");
      touch(200, 70, 262, 70, 3000); heard("bar, six rooms");
      speaker_tiles_set(h, 10); lv_obj_scroll_to_y(s_list, 90, LV_ANIM_OFF); go(50); P = (lv_point_t){ 100, 170 }; DOWN = true; go(30); for (int k = 0; k < 40; k++) { P.x++; go(10); } printf("said [%s] [%s] hidden %d scroll %d\n", lv_label_get_text(s_say_name), lv_label_get_text(s_say_n), lv_obj_has_flag(s_say, LV_OBJ_FLAG_HIDDEN), (int)lv_obj_get_scroll_y(s_list)); pic("tiles-held");
      speaker_tiles_close(false); printf("closed under it: ends %d up %d left %d\n", V_ENDS, speaker_tiles_up(), s_root != NULL); DOWN = false; go(400); }
    return 0;
}
"""

# every tile's own number while a finger moves a volume (31 Dec)
PCT = MAIN[:MAIN.index("int main(")] + r"""
static const st_room_t Q[] = { { "Den", "", ST_IN, false, 0, 100 }, { "Living Room", "", ST_IN, false, 7, 100 }, { "Upstairs Reading Room", "", ST_IN, false, 48, 100 }, { "Kitchen", "", ST_IN, false, 100, 100 },
    { "The Very Large Sunroom by the Garden", "", ST_IN, false, 75, 100 }, { "Patio", "", ST_QUIET, false, 30, 100 }, { "Garage", "", ST_IN, false, 20, 100, true }, { "Basement", "Playing the TV", ST_OTHER, true, 40, 100 } };
static long PX; static int LAY;
static void px(lv_event_t *e) { const lv_area_t *a = lv_event_get_param(e); PX += lv_area_get_size(a); }
static void laid(lv_event_t *e) { LAY++; }
static void nums(const char *w) { printf("N %s: opa %d", w, s_pct.opa); for (int i = 0; i < s_n; i++) printf(" [%s]", s_t[i].f.pct); printf("\n"); }
static void hold(int x, int y, int to) { P = (lv_point_t){ x, y }; DOWN = true; go(30); while (P.x != to) { P.x += to > P.x ? 1 : -1; go(10); } }
static uint16_t rest[466 * 466];
int main(int c, char **v)
{
    if (c > 1) dir = v[1];
    lv_init(); lv_display_t *d = lv_display_create(466, 466); lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, shown);
    lv_indev_t *in = lv_indev_create(); lv_indev_set_type(in, LV_INDEV_TYPE_POINTER); lv_indev_set_read_cb(in, finger); lv_timer_set_period(lv_indev_get_read_timer(in), 10);
    speaker_tiles_group(46, 100); speaker_tiles_open(lv_screen_active(), COL, Q, 8, &ASK); land(); go(50);
    nums("rest"); pic("pct-1-rest"); memcpy(rest, fb, sizeof fb);
    { lv_point_t z; lv_text_get_size(&z, "100%", &inter_semibold_20, 0, 0, 999, 0); lv_area_t n, b = { 0, 0, TILE_W - 1, TILE_H - 1 }; pct_area(&b, &n); printf("box %d..%d %d..%d text %d\n", (int)n.x1, (int)n.x2, (int)n.y1, (int)n.y2, (int)z.x); }
    hold(100, 270, 128); nums("a tile"); pic("pct-2-tile");
    /* one number changed: its area, no other tile's */
    lv_display_add_event_cb(d, px, LV_EVENT_INVALIDATE_AREA, NULL); lv_obj_add_event_cb(s_list, laid, LV_EVENT_LAYOUT_CHANGED, NULL);
    PX = 0; pct_to(&s_t[0].f, 1); printf("one number: %ld px\n", PX); PX = 0; pct_to(&s_t[0].f, 1); printf("the same: %ld px\n", PX); pct_to(&s_t[0].f, 0); printf("layouts %d\n", LAY);
    DOWN = false; go(100); nums("just lifted");
    { st_room_t h[8]; memcpy(h, Q, sizeof h); h[2].vol = 11; speaker_tiles_set(h, 8); nums("an older answer"); }
    go(450); nums("still"); go(150); printf("fading %d\n", s_pct.opa > 0 && s_pct.opa < 255); go(200); nums("gone");
    speaker_tiles_set(Q, 8); speaker_tiles_group(46, 100); go(100); pic(""); printf("as at rest %d\n", !memcmp(rest, fb, sizeof fb));
    hold(200, 70, 232); nums("the bar"); pic("pct-3-bar");
    { bool ok = true; char b[8]; for (int i = 0; i < 5; i++) { snprintf(b, 8, "%d%%", s_t[i].r.vol); ok &= !strcmp(b, s_t[i].f.pct); } printf("each its own %d, moved %d\n", ok, s_t[2].r.vol > 48); }
    DOWN = false; go(200); hold(200, 70, 215); nums("held again"); go(900); printf("stays %d\n", s_pct.opa); 
    speaker_tiles_close(true); printf("closing %d\n", s_pct.opa); land(); DOWN = false; go(900); printf("away %d %d\n", s_pct.opa, s_n);
    return 0;
}
"""


class Tiles(unittest.TestCase):
    @unittest.skipUnless(H.available(), "no LVGL here")
    def test_every_tiles_number(self):
        c = "\n".join(x for x in read("speaker_tiles.c").splitlines()
                      if not (x.startswith("#include") and not any(k in x for k in ("speaker_tiles.h", "icon_tv.h", "string.h", "music_logic.h", "sonos_parse.h", "_private.h"))))
        out = H.run(STUBS + c + PCT, *(FW / f for f in ("inter_semibold_22.c", "inter_semibold_21.c", "inter_semibold_20.c", "inter_semibold_17.c", "inter_regular_17.c", "music_logic.c", "sonos_parse.c")), args=[os.environ.get("TILES_OUT", "")])
        n = {m[1]: (int(m[2]), re.findall(r"\[(.*?)\]", m[3])) for m in re.finditer(r"^N (.*?): opa (\d+)(.*)$", out, re.M)}
        self.assertEqual(n["rest"], (0, [""] * 8))
        opa, t = n["a tile"]
        self.assertEqual((opa, t[:2], t[3:]), (255, ["0%", "7%"], ["100%", "75%", "", "", ""]))     # not in the music, or not told yet: none
        self.assertTrue(48 < int(t[2][:-1]) < 60, t)
        self.assertEqual(n["just lifted"], (255, t))
        self.assertEqual(n["an older answer"], (255, t))                                            # it doesn't jump back
        self.assertEqual((n["still"], n["gone"][0]), ((255, t), 0))
        x1, x2, y1, y2, w = map(int, re.search(r"box (\d+)\.\.(\d+) (\d+)\.\.(\d+) text (\d+)", out).groups())
        self.assertTrue(w <= x2 - x1 + 1 and y1 >= 45 and y2 < 72, out)                                  # "100%" whole, in the name's first line
        c = read("speaker_tiles.c")
        self.assertIn("#define NAME_W   (TILE_W - TEXT_X - PCT_R - PCT_W - 2)", c)                         # and no name reaches it
        px = int(re.search(r"one number: (\d+) px", out)[1])
        self.assertTrue(0 < px < 2000, px)
        for k in ("the same: 0 px\nlayouts 0", "fading 1", "as at rest 1", "each its own 1, moved 1", "stays 255", "closing 0", "away 0 0"):
            self.assertIn(k + "\n", out)
        self.assertEqual(n["held again"][0], 255)

    @unittest.skipUnless(H.available(), "no LVGL here")
    def test_on_the_glass(self):
        c = "\n".join(x for x in read("speaker_tiles.c").splitlines()
                      if not (x.startswith("#include") and not any(k in x for k in ("speaker_tiles.h", "icon_tv.h", "string.h", "music_logic.h", "sonos_parse.h", "_private.h"))))
        out = H.run(STUBS + c + MAIN, *(FW / f for f in ("inter_semibold_22.c", "inter_semibold_21.c", "inter_semibold_20.c", "inter_semibold_17.c", "inter_regular_17.c", "music_logic.c", "sonos_parse.c")), args=[os.environ.get("TILES_OUT", "")])
        say = dict(x.split(": ", 1) for x in out.splitlines() if re.match(r"[^:]+: .* up \d y", x))
        g = lambda k: re.match(r"(.*) ?up (\d) y (\d+) buzz (\d)", say[k]).groups()  # noqa: E731
        job = lambda k: g(k)[0].strip()  # noqa: E731
        self.assertIn("made before it moves: 10 rooms, 10 tiles, y 466, pictures 1, wait 0", out)   # all there, nothing comes in later
        self.assertEqual(job("a tap as it slides"), "")
        self.assertEqual(say["tap, a quiet room"], "[in Den] up 1 y 0 buzz 0")      # one job, the sheet stays
        self.assertEqual(job("tap it again"), "[out Den]")
        self.assertEqual(job("a tap that shook"), "[in Den]")
        self.assertEqual(job("9 px sideways"), "")
        self.assertEqual(say["the last room"], "[out Kitchen] up 1 y 0 buzz 0")     # it pauses, and its tile stays white
        self.assertEqual(re.findall(r"^now (\d)", out, re.M), ["0", "0"])
        self.assertEqual((say["rested, in the music"].strip(), say["rested, a quiet room"].strip()), ("up 1 y 0 buzz 0",) * 2)    # a rest is nothing, however long
        self.assertIn("pops there 0\n", out)                                         # nothing to take over: no pop
        self.assertIn("buzz 0\ngrew 1 back 1\n", out)
        self.assertEqual(job("a slow tap"), "[in Den]")
        self.assertIn("grew 1 back 1 new look 1\n", out)                             # white at once, also while it's grown
        self.assertEqual((job("pushed, a quiet room"), g("pushed, a quiet room")[3]), ("[take Den]", "1"))   # one buzz, at the push, not at the lift
        self.assertEqual(say["and let go"].strip(), "up 0 y 0 buzz 0")
        self.assertEqual(say["a scroll"].strip(), "up 1 y 0 buzz 0")
        self.assertIn("buzz 0\ngrew 0\ncan pull 0", out)
        self.assertEqual(re.findall(r"^can pull (\d)", out, re.M), ["0", "1"])      # scrolled down: it scrolls first
        self.assertEqual((job("tap, the TV"), g("tap, the TV")[3]), ("[take Basement]", "0"))   # never joined
        self.assertIn("up 0 kept 0", out)
        self.assertEqual((job("pushed, other music"), g("pushed, other music")[3]), ("[take Guest Room]", "1"))
        self.assertIn("order kept 1, garage 0 kitchen 1", out)                       # each in its place, never re-sorted
        self.assertEqual((job("a tap in a pull"), say["sprang back"].strip(), say["pulled down"].strip()), ("", "up 1 y 0 buzz 0", "up 0 y 0 buzz 0"))
        self.assertIn("empty: wait 1\nthen 10 wait 0", out)
        self.assertIn("end: under the last row 90", out)
        t = [re.match(r"tile (\d+) (\d+) (\d+)x(\d+) bg (\d+) ink (\w+) lines (\d) \[(.*?)\] \[(.*?)\] image (\d)", x).groups() for x in out.splitlines() if x.startswith("tile ")]
        self.assertEqual([(int(a), int(b)) for a, b, *_ in t], [(42 + i % 2 * 196, 112 + i // 2 * 114) for i in range(10)])
        self.assertEqual({(w, h) for _, _, w, h, *_ in t}, {("186", "104")})
        self.assertEqual([(x[4], x[5].lower()) for x in t], [("102", "ffffff")] * 2 + [("36", "ffffff")] * 8)
        self.assertEqual((t[1][7], t[1][6]), ("Living Room", "2"))                  # breaks between words, clear of the number's column
        self.assertEqual((t[2][7], t[2][6]), ("Upstairs Reading R\u2026", "2"))
        self.assertTrue(t[7][7].endswith("\u2026") and t[7][6] == "2", t[7])         # only then cut
        self.assertEqual((t[8][8], t[8][9]), ("Playing the TV", "1"))
        self.assertTrue(t[9][8].endswith("\u2026") and t[9][9] == "0" and t[9][6] == "1", t[9])
        self.assertTrue(all(x[8] == "" for x in t[:8]))                              # no grey line on the others

        # its volume: one touch, one thing
        v = {}
        for m in re.finditer(r"^VOL ([^:]+): (.*?) (-?\d+)>(-?\d+) ends (\d+) ticks (\d+) bar (\d+) fills ([\d ]+) vols ([-\d ]+) asked \[(.*)\] scroll (-?\d+) y (\d+)$", out, re.M):
            v[m[1]] = dict(who=m[2], frm=int(m[3]), to=int(m[4]), ends=int(m[5]), ticks=int(m[6]), bar=int(m[7]), w=[int(x) for x in m[8].split()], vol=[int(x) for x in m[9].split()], asked=m[10], scroll=int(m[11]))
        self.assertEqual((v["start"]["w"][:4], v["start"]["bar"]), ([186 * 24 // 45, 186 * 12 // 45, 0, 0], 18))
        t1 = v["tile sideways"]
        self.assertEqual((t1["who"], t1["frm"], t1["ends"], t1["asked"]), ("Kitchen", 24, 1, ""))          # a slide never adds or removes a room, its last value always goes
        self.assertTrue(24 < t1["to"] <= 27)                                                                # louder at its own pace, however fast the finger
        self.assertEqual(t1["vol"][1], 12)                                                                  # only that room
        self.assertEqual(t1["bar"], (t1["to"] + 12 + 1) // 2)                                               # the bar goes along
        self.assertLess(v["tile down fast"]["to"], 10)                                                      # quieter at once
        self.assertEqual((v["tile slow and far"]["to"], v["tile slow and far"]["asked"]), (39, ""))         # 15 a drag
        for k in ("diagonal", "sideways, a quiet room"):
            self.assertEqual((v[k]["who"], v[k]["asked"], v[k]["vol"], v[k]["scroll"]), ("-", "", v["start"]["vol"], 0), k)     # nothing at all
        self.assertEqual((v["tap that shook"]["who"], v["tap that shook"]["asked"]), ("-", "[out Kitchen]"))   # a tap never moves a volume
        self.assertEqual((v["up, on a tile"]["who"], v["up, on a tile"]["asked"], v["up, on a tile"]["scroll"] > 50), ("-", "", True))
        self.assertEqual((v["a short pull on a tile"]["who"], v["a short pull on a tile"]["asked"]), ("-", ""))
        b = v["bar right"]
        self.assertEqual((b["who"], b["frm"], b["ends"]), ("all", 18, 1))
        self.assertTrue(18 < b["to"] <= 33 and b["vol"][0] > 24 and b["vol"][1] > 12)                       # both rooms go with it, live
        self.assertEqual((v["bar to nothing"]["to"], v["bar to nothing"]["w"][:2], v["bar to nothing"]["ticks"]), (0, [0, 0], 1))    # nothing left of it, one tick at the end
        j = v["a room joins"]
        self.assertEqual((j["asked"], j["vol"][3], j["w"][3]), ("[in Den]", 18, 186 * 18 // 60))       # at the music's volume, filled at once, by its own limit
        x = v["six"]
        self.assertEqual((x["w"][0], x["w"][1], x["w"][4]), (186, 0, 186))                                 # full, at 0, and past its limit: full, not lowered
        self.assertEqual(x["vol"][4], 70)
        y = v["bar, six rooms"]
        self.assertTrue(y["vol"][3] > 30 and y["vol"][3] <= 60 and y["vol"][0] == 45 and y["vol"][2] <= 45)
        self.assertRegex(out, r"said \[Upstairs Reading Room\] \[2[3-9]%\] hidden 0 scroll 90")                 # whose volume it is, in the bar's place
        self.assertIn("closed under it: ends 1 up 0 left 0", out)                                           # its last value goes, and nothing of the sheet stays

    def test_way_and_fill(self):
        out = H.run(r"""#include <stdio.h>
#include <stdlib.h>
#include "speaker_tiles_logic.h"
int main(void) { int p[][2] = { {9,0},{10,0},{-12,7},{12,8},{12,9},{8,12},{8,13},{0,-10},{-3,20},{11,11} }; for (int i = 0; i < 10; i++) printf("%d", st_way(p[i][0], p[i][1]));
 printf(" %d %d %d %d %d %d", st_fill(186, 0, 45), st_fill(186, 45, 45), st_fill(186, 45, 60), st_fill(186, 70, 45), st_fill(186, -1, 45), st_fill(186, 1, 0)); }""")
        self.assertEqual(out, "0113332223 0 186 139 186 0 0")

    def test_order_and_rules(self):
        out = H.run(r"""#include <stdio.h>
#include "speaker_tiles_logic.h"
int main(void) { st_state_t s[6] = { ST_OTHER, ST_QUIET, ST_IN, ST_OTHER, ST_IN, ST_QUIET }; int o[6]; st_order(s, 6, o); for (int i = 0; i < 6; i++) printf("%d", o[i]);
 printf(" %d%d%d%d%d %06x", st_state_of(1, 1, 0), st_state_of(1, 0, 1), st_state_of(0, 0, 0), st_state_of(0, 1, 0), st_state_of(0, 0, 1), st_dark(0xC86432)); }""")
        self.assertEqual(out, "241503 00122 6e371b")

    def test_wired(self):
        m, n = read("music.c"), read("nav.c")
        for gone in ("sheet_row", "pick_build", "Tap a name", "In this group", "radio("):
            self.assertNotIn(gone, m + read("music_logic.c"))
        j = H.func(m, "static bool spk_join(const char *name, bool in)")
        self.assertEqual(j.count("post_room(m->name, in);"), 1)
        self.assertNotIn("select\"", j)
        self.assertIn("music_untick_allowed(m->selected, on)", j)
        self.assertNotIn("_HOLD", read("speaker_tiles.c") + read("speaker_tiles_logic.h"))                    # the shared push, no hold of its own
        vol = H.func(m, "static void spk_vol(const char *room, int v, int from, bool last)")
        self.assertIn("if (n || v != from) {", vol)                                                          # never just for a touch
        self.assertIn("s_vol_final = v;", vol)                                                               # the last one always, after the one on its way
        self.assertIn("if (!pick_open() || s_vol_held) return;", H.func(m, "static void spk_fill(void)"))      # nothing older under the finger
        self.assertIn("sd_summary(buf, MBUF, s_open && speaker_tiles_up())", m)                               # each room's own volume, while it's up
        k = H.func(m, "static void spk_take(const char *room)")
        self.assertEqual((k.count("post_job("), 'post_job(J_ROOM, "select", name);' in k), (1, True))
        f = H.func(m, "static void spk_fill(void)")
        self.assertLess(f.index("if (atomic_load(&s_room_jobs)) return;"), f.index("speaker_tiles_set("))    # nothing older than the tap
        self.assertIn("s_d->rooms[i].selected = s_tapped.in;", f)                                             # nobody answered: as it was
        self.assertIn("pick_show(false);", H.func(m, "void music_hidden(void)"))
        self.assertIn('"speaker_tiles.c"', read("CMakeLists.txt"))
        d = n[n.index('if (!strncmp(what, "tiles ", 6))'):]
        d = d[:d.index("\n    }\n")]
        self.assertIn("if (n && (s_panel || !nav_on_home())) return false;", d)                               # the made-up one: never over Music
        self.assertIn("ASK = { tiles_join, tiles_take, tiles_vol };", d)
        self.assertNotRegex(H.func(n, "static void tiles_vol(const char *room, int v, int from, bool last)"), r"music_|post_job|sd_|send")
        self.assertNotRegex(read("speaker_tiles.c"), r"post_job|sd_\w+\(|send_volume")                        # it only asks: nothing of a speaker in it
        self.assertNotRegex(d + H.func(n, "static bool tiles_join(const char *name, bool in)") + H.func(n, "static void tiles_take(const char *name)"), r"music_|post_job|sd_")
        s = read("sonos_direct.c")
        self.assertIn('s_g[s_ng].tv = *ht && sp_tv_in_use(turi, ht);', s)             # a TV only left on that input is a quiet room


if __name__ == "__main__":
    unittest.main()
