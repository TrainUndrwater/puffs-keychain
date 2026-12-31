"""31 Dec: a face tapped in the switcher. The zoom waited for home's frame (65 to 172 ms, 1.1 s for a face of another size, whose
file was opened at the old size first). It begins with the tap now, from the card's still; home's frame takes over where it lands."""
import pathlib
import unittest

from test_home_picker import read, run

PICTURE = r"""
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "home_picker_logic.h"
static uint16_t px[464][464], home[466][466], card[HP_BOX][HP_BOX], glass[466][466], part[466][466], blit[466][466];
static bool lit(uint16_t c) { return (c >> 11) > 3 || ((c >> 5) & 63) > 7 || (c & 31) > 3; }
static bool in(int x, int y, int cy, int r) { return (x - 233) * (x - 233) + (y - cy) * (y - cy) < r * r; }
static void size(int w, int h, int top, int dx, bool over) {
    hp_rect_t all = { 0, 0, 465, 465 }, cb = { 0, 0, HP_BOX - 1, HP_BOX - 1 };
    memset(px, 0, sizeof px); memset(home, 0, sizeof home); memset(card, 0, sizeof card);
    uint16_t *p = &px[0][0];
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) p[y * w + x] = over || ((x / 40 + y / 40) & 1) ? 0xFFFF : 0;
    hp_face_t f = { p, w, h, w / 2, 0, 256, top, dx, over };
    hp_draw(&home[0][0], 466, 0, 0, all, &f, NULL, 233, 233, 256, 0, false);
    hp_draw(&card[0][0], HP_BOX, 0, 0, cb, &f, NULL, HP_BOX / 2, HP_BOX / 2, HP_K, 256, true);
    for (int smooth = 0; smooth < 2; smooth++) {
        /* landed: the same picture in the same place as home's, only softer: right wherever home is one colour for 3 px round */
        memset(glass, 0, sizeof glass);
        hp_zoom_card(&glass[0][0], 466, 0, 0, all, &card[0][0], 233, 233, 256, 0, smooth);
        int seen = 0, bad = 0;
        for (int y = 3; y < 463; y++) for (int x = 3; x < 463; x++) {
            if (!in(x, y, 233, 226)) continue;
            bool same = true;
            for (int d = -3; d <= 3 && same; d++) for (int e = -3; e <= 3; e++) if (home[y + d][x + e] != home[y][x]) { same = false; break; }
            if (same) { seen++; bad += lit(glass[y][x]) != lit(home[y][x]); }
        }
        assert(seen > 90000 && bad == 0);
        /* in strips as in one, every size, off the glass too */
        for (int k = HP_K; k <= 256; k += 9) {
            memset(glass, 0, sizeof glass); memset(part, 0, sizeof part);
            hp_zoom_card(&glass[0][0], 466, 0, 0, all, &card[0][0], 233, HP_CY, k, 256, smooth);
            for (int y = 0; y < 466; y += 31) {
                hp_rect_t q = { 0, y, 465, y + 30 > 465 ? 465 : y + 30 };
                hp_zoom_card(&part[y][0], 466, 0, y, q, &card[0][0], 233, HP_CY, k, 256, smooth);
            }
            assert(!memcmp(glass, part, sizeof glass));
        }
    }
    /* it begins as the card itself */
    memset(glass, 0, sizeof glass); memset(blit, 0, sizeof blit);
    hp_zoom_card(&glass[0][0], 466, 0, 0, all, &card[0][0], HP_CX, HP_CY, HP_K, 256, false);
    hp_blit(&blit[0][0], 466, 0, 0, all, &card[0][0], HP_CX, HP_CY);
    for (int y = 0; y < 466; y++) for (int x = 0; x < 466; x++) if (in(x, y, HP_CY, 153)) assert(glass[y][x] == blit[y][x]);
}
int main(void) {
    size(380, 380, 86, 0, false); size(456, 380, 86, 9, false); size(464, 464, 1, 0, true);
    assert(233 + hp_pitch(HP_GONE_K) - HP_R > 465);   /* the neighbours' stills go once they are off the glass */
    return 0;
}
"""

STUBS = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define HP_K 174
#define HD_SIDE 464
#define GROW_S 0.2f
#define ZOOM_D 1.0f
#define HOME_WAIT_MS 1500
#define MAKE_WAIT_MS 8000
#define use_log(...) ((void)s_clicks, (void)s_clicks_not)
typedef struct { int w, h; } hdr_t;
typedef struct { hdr_t header; } lv_image_dsc_t;
typedef struct { int w, h; char face[24]; } vcf_look_t;
typedef struct { int on; } lv_timer_t;
typedef struct { uint16_t *px; int face; } card_t;
enum { ST_OFF, ST_REST, ST_WAIT, ST_GROW };
enum { MID_CARD, MID_HOME, MID_LIVE };
enum { FACES, DRAWINGS };
static int s_st, s_mid, s_k, s_side, s_n = 3, s_i = 1, s_zoom1_ms, s_made, s_clicks, s_clicks_not;
static bool s_chosen, s_wait_make, room = true;
static int64_t now, s_chosen_at, s_wait_at;
static uint32_t s_gid[3] = { 5, 6, 7 }, s_make, s_make_id;
static char s_face[3][24] = { "a", "b", "c" }, s_make_name[12] = ".d6", *s_name, pal[24];
static vcf_look_t s_look[3] = { { 380, 380, "a" }, { 456, 380, "b" }, { 380, 380, "c" } }, look, *s_home_look = &look;
static uint16_t still[1];
static card_t s_card[3];
static lv_timer_t timer, *s_wait_t = &timer;
static lv_image_dsc_t frame;
static bool over, springs, due; static int gone, homes, wrong, saved_reads, fulls;
static void (*done)(void *);
static int64_t us(void) { return now * 1000; }
static int ms_since(int64_t t) { return (int)(now - t / 1000); }
static void lv_timer_pause(lv_timer_t *t) { t->on = 0; } static void lv_timer_resume(lv_timer_t *t) { t->on = 1; }
static void lv_label_set_text(char *l, const char *s) { (void)l; (void)s; }
static void switch_show(bool on) { (void)on; }
static void changed(void) {}
static void worker_poke(void) {}
static void music_drop_pictures(void) {}
static void move_begin(void) {} static void move_said(const char *w) { (void)w; }
static void size_exec(void *o, int32_t v) { (void)o; s_k = v; }
static void gp_spring(void *o, void (*a)(void *, int32_t), void (*d)(void *), float f, float t, float v, float s, float z) {
    (void)o; (void)a; (void)f; (void)t; (void)v; (void)s; (void)z; springs = true; done = d; }
static card_t *card_of(int f) { for (int i = 0; i < 3; i++) if (s_card[i].face == f) return &s_card[i]; return NULL; }
static void card_free(card_t *c) { c->px = NULL; c->face = -1; gone++; }
static void hold_still(void) { if (room) { card_of(s_i)->px = still; s_mid = MID_CARD; } }
static void live_end(void) { if (s_mid == MID_LIVE) s_mid = MID_CARD; }
static void full_make(void) { fulls++; }
static bool look_ok(int i) { (void)i; return true; }
static const char *sprites_pal(void) { return pal; }
static long hd_id(const char *n, bool *m) { (void)m; return n[0] == '.' ? n[2] - '0' : -1; }
static bool sprites_guest_over(void) { return over; }
static bool sprites_size_fits(int w, int h) { (void)w; (void)h; return true; }
static bool sprites_set_pal_known(const char *n, int w, int h) { strcpy(pal, n); assert(w > 0 && h > 0); over = false; return true; }
static const lv_image_dsc_t *vcface_frame(void) { return &frame; }
static void vcface_drawing_look(vcf_look_t *l, const char *n) { (void)n; l->w = l->h = 464; }
static void vcface_set_look_later(const vcf_look_t *l) { (void)l; due = true; }
static void vcface_clock_now(void) { assert(s_st != ST_GROW); due = false; }
static void nav_picker_home(bool chosen) { (void)chosen; homes++; if (due || (s_k == 256 && !over && ms_since(s_wait_at) < HOME_WAIT_MS)) wrong++; s_st = ST_OFF; }
static void choose(void);
"""

FLOW = r"""
static void start(int side, int mid) {
    s_side = side; s_mid = mid; s_st = ST_REST; s_k = HP_K; homes = wrong = gone = fulls = 0; springs = due = false; timer.on = 0; over = true;
    for (int i = 0; i < 3; i++) s_card[i] = (card_t){ still, i };
    now += 100000;
}
static void frame_in(int w, int h) { frame.header.w = w; frame.header.h = h; over = true; }
static void lands(void) { now += 260; s_k = 256; springs = false; done(NULL); }
int main(void) {
    /* another face: the zoom is under way as choose() returns, whatever home's frame does */
    strcpy(pal, "a"); start(FACES, MID_LIVE); choose();
    assert(s_st == ST_GROW && springs && s_chosen && !homes && !strcmp(pal, "b") && look.w == 456);
    now += 120; frame_in(456, 380); wait_cb(&timer);
    assert(s_st == ST_GROW && !homes && s_in_ms == 120);           /* there early: it waits for the zoom's end */
    lands(); assert(homes == 1 && !wrong && !fulls && s_zoomed_ms == 380);
    /* its frame comes late: the large still stays, then home */
    strcpy(pal, "a"); start(FACES, MID_CARD); choose(); frame.header.w = 380; lands();
    assert(s_st == ST_WAIT && !homes && timer.on);
    now += 400; wait_cb(&timer); assert(!homes);
    frame_in(456, 380); wait_cb(&timer); assert(homes == 1 && !wrong);
    /* never: not for ever */
    strcpy(pal, "a"); start(FACES, MID_CARD); choose(); over = false; lands(); now += 1500; wait_cb(&timer); assert(homes == 1);
    /* the same face, at once too */
    strcpy(pal, "b"); look = s_look[1]; start(FACES, MID_HOME); choose(); assert(s_st == ST_GROW && springs && !s_chosen);
    frame_in(456, 380); lands(); assert(homes == 1 && !wrong);
    /* a drawing: at once, its file made meanwhile; it lands before that is done */
    strcpy(pal, "b"); start(DRAWINGS, MID_CARD); s_made = 0; choose(); assert(s_st == ST_GROW && springs && s_make == 6);
    lands(); assert(s_st == ST_WAIT && !homes);
    s_made = 1; wait_cb(&timer); assert(!homes && !strcmp(pal, ".d6"));
    frame_in(464, 464); wait_cb(&timer); assert(homes == 1 && !wrong);
    /* closed as it grew (an alert, a call): what still comes does nothing */
    strcpy(pal, "a"); start(FACES, MID_CARD); choose(); s_st = ST_OFF; wait_cb(&timer); assert(!timer.on && !homes); done(NULL); assert(!homes);
    /* no still, no room for one: home's own picture grows, as before */
    strcpy(pal, "a"); start(FACES, MID_LIVE); room = false; s_card[1].px = NULL; choose();
    assert(s_st == ST_WAIT && !springs && gone == 2);
    frame_in(456, 380); wait_cb(&timer); assert(s_st == ST_GROW && springs && s_mid == MID_HOME && fulls == 1);
    lands(); assert(homes == 1 && !wrong);
    (void)saved_reads; (void)s_make_id;
    return 0;
}
"""


class PickGo(unittest.TestCase):
    def test_the_still_lands_as_home(self):
        run(PICTURE, "home_picker_logic.c")

    def test_the_zoom_begins_with_the_tap(self):
        p = read("home_picker.c")
        run(STUBS + p[p.index("static int s_zoomed_ms, s_in_ms;"):p.index("// ------------------------------------------------------------------ touch\n")] + FLOW)

    def test_a_new_size_is_not_opened_at_the_old_one(self):
        s = read("sprites.c")
        t = s[s.index("static void player_task(void *arg)\n{"):]
        again = t.index("        if (s_resize_w) continue;\n")
        self.assertLess(t.index("if (s_guest_gen != g_gen) {"), again)   # after the lock it waits for there ...
        self.assertLess(again, t.index("f = open_state(want, &h);"))     # ... and before home's file
        self.assertLess(t.index("if (!f && s_resize_w) continue;"), t.index('face_open_log("won\'t open")'))

    def test_nothing_from_the_card_or_to_flash_with_the_tap(self):
        s, p = read("sprites.c"), read("home_picker.c")
        k = s[s.index("static bool set_pal("):s.index("bool sprites_set_pal(const char *pal)")]
        self.assertIn("if (!known && !sprites_pal_present(pal)) return false;", k)
        self.assertIn("(known || read_hdr(pal, &h))", k)
        self.assertIn("if (!known) pal_save();", k)
        self.assertIn("if (known) s_single_due = true;", k)
        closed = p[p.index("void home_picker_closed(void)"):p.index("void home_picker_freed(void)")]
        self.assertIn("sprites_save_pal();", closed)   # every way out remembers it


if __name__ == "__main__":
    unittest.main()
