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
static const st_ask_t ASK = { join, take };
static void say(const char *what) { printf("%s: %s up %d y %d buzz %d\n", what, LOG, speaker_tiles_up(), (int)s_y, BUZZ); LOG[0] = 0; BUZZ = 0; }
static const char *dir = "";
static void pic(const char *n) { lv_obj_invalidate(lv_screen_active()); lv_refr_now(NULL); if (!*dir) return; char q[300]; snprintf(q, sizeof q, "%s/%s.565", dir, n); FILE *f = fopen(q, "wb"); fwrite(fb, 1, sizeof fb, f); fclose(f); }
static const st_room_t R[] = { { "Kitchen", "", ST_IN }, { "Living Room", "", ST_IN }, { "Upstairs Reading Room", "", ST_QUIET }, { "Den", "", ST_QUIET }, { "Patio", "", ST_QUIET }, { "Garage", "", ST_QUIET }, { "Workshop", "", ST_QUIET },
    { "The Very Large Sunroom by the Garden", "", ST_QUIET }, { "Basement", "Playing the TV", ST_OTHER, true }, { "Guest Room", "Playing Morning Jazz with a long name", ST_OTHER } };
static const uint32_t COL[3] = { 0xA0603C, 0x7C4A78, 0x2E5A78 };
static void again(void) { speaker_tiles_close(false); memset(ARM, 0, sizeof ARM); speaker_tiles_open(lv_screen_active(), COL, R, 10, &ASK); land(); go(50); LOG[0] = 0; }
int main(int c, char **v)
{
    if (c > 1) dir = v[1];
    lv_init(); lv_display_t *d = lv_display_create(466, 466); lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, shown);
    lv_indev_t *in = lv_indev_create(); lv_indev_set_type(in, LV_INDEV_TYPE_POINTER); lv_indev_set_read_cb(in, finger); lv_timer_set_period(lv_indev_get_read_timer(in), 10);
    speaker_tiles_open(lv_screen_active(), COL, R, 10, &ASK);
    printf("made before it moves: %d rooms, %d tiles, y %d, pictures %d, wait %d\n", s_n, (int)lv_obj_get_child_count(s_list) - 1, (int)s_y, PICS, s_wait != NULL);
    touch(120, 120, 120, 120, 50); say("a tap as it slides");
    land(); go(50); pic("tiles-top");
    for (int i = 0; i < 10; i++) { lv_area_t a; lv_obj_get_coords(s_t[i].box, &a); lv_point_t z; const lv_font_t *f = &inter_semibold_21; lv_text_get_size(&z, lv_label_get_text(s_t[i].name), f, 0, LINE_H - lv_font_get_line_height(f), TEXT_W, 0);
        printf("tile %d %d %dx%d bg %d ink %06x lines %d [%s] [%s] image %d\n", (int)a.x1, (int)a.y1, (int)lv_area_get_width(&a), (int)lv_area_get_height(&a), lv_obj_get_style_bg_opa(s_t[i].box, 0), (unsigned)lv_color_to_u32(lv_obj_get_style_text_color(s_t[i].name, 0)) & 0xFFFFFF, (int)(z.y + 2) / LINE_H, lv_label_get_text(s_t[i].name), lv_label_get_text(s_t[i].line), lv_obj_check_type(s_t[i].icon, &lv_image_class)); }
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
    return 0;
}
"""


class Tiles(unittest.TestCase):
    @unittest.skipUnless(H.available(), "no LVGL here")
    def test_on_the_glass(self):
        c = "\n".join(x for x in read("speaker_tiles.c").splitlines()
                      if not (x.startswith("#include") and not any(k in x for k in ("speaker_tiles.h", "icon_tv.h", "string.h"))))
        out = H.run(STUBS + c + MAIN, *(FW / f for f in ("inter_bold_28.c", "inter_semibold_21.c", "inter_regular_17.c")), args=[os.environ.get("TILES_OUT", "")])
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
        self.assertIn("tints 1\n", out)                                              # its colours once a song
        self.assertIn("order kept 1, garage 0 kitchen 1", out)                       # each in its place, never re-sorted
        self.assertEqual((job("a tap in a pull"), say["sprang back"].strip(), say["pulled down"].strip()), ("", "up 1 y 0 buzz 0", "up 0 y 0 buzz 0"))
        self.assertIn("empty: wait 1\nthen 10 wait 0", out)
        self.assertIn("end: under the last row 90", out)
        t = [re.match(r"tile (\d+) (\d+) (\d+)x(\d+) bg (\d+) ink (\w+) lines (\d) \[(.*?)\] \[(.*?)\] image (\d)", x).groups() for x in out.splitlines() if x.startswith("tile ")]
        self.assertEqual([(int(a), int(b)) for a, b, *_ in t], [(42 + i % 2 * 196, 76 + i // 2 * 114) for i in range(10)])
        self.assertEqual({(w, h) for _, _, w, h, *_ in t}, {("186", "104")})
        self.assertEqual([(x[4], x[5].lower()) for x in t], [("255", "1c1016")] * 2 + [("36", "ffffff")] * 8)
        self.assertEqual((t[2][7], t[2][6]), ("Upstairs Reading Room", "2"))       # whole, on two lines
        self.assertTrue(t[7][7].endswith("\u2026") and t[7][6] == "2", t[7])         # only then cut
        self.assertEqual((t[8][8], t[8][9]), ("Playing the TV", "1"))
        self.assertTrue(t[9][8].endswith("\u2026") and t[9][9] == "0" and t[9][6] == "1", t[9])
        self.assertTrue(all(x[8] == "" for x in t[:8]))                              # no grey line on the others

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
        k = H.func(m, "static void spk_take(const char *room)")
        self.assertEqual((k.count("post_job("), 'post_job(J_ROOM, "select", name);' in k), (1, True))
        f = H.func(m, "static void spk_fill(void)")
        self.assertLess(f.index("if (atomic_load(&s_room_jobs)) return;"), f.index("speaker_tiles_set("))    # nothing older than the tap
        self.assertIn("s_d->rooms[i].selected = s_tapped.in;", f)                                             # nobody answered: as it was
        self.assertIn("pick_show(false);\n    speaker_tiles_free();", H.func(m, "void music_hidden(void)"))
        self.assertIn('"speaker_tiles.c"', read("CMakeLists.txt"))
        d = n[n.index('if (!strncmp(what, "tiles ", 6))'):]
        d = d[:d.index("\n    }\n")]
        self.assertIn("if (n && (s_panel || !nav_on_home())) return false;", d)                               # the made-up one: never over Music
        self.assertNotRegex(d + H.func(n, "static bool tiles_join(const char *name, bool in)") + H.func(n, "static void tiles_take(const char *name)"), r"music_|post_job|sd_")
        s = read("sonos_direct.c")
        self.assertIn('s_g[s_ng].tv = *ht && sp_tv_in_use(turi, ht);', s)             # a TV only left on that input is a quiet room


if __name__ == "__main__":
    unittest.main()
