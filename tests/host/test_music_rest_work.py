"""31 Dec: the Speakers sheet stood still for 217 ms on its way up, just after Music had opened: music_tick held the display
lock for the ring's picture and all the Recent cards. It waits for any sheet, spring or finger now, does what isn't seen last and
one at a time, a card a round, and the same cards aren't made twice."""
import re
import unittest

import lvgl_host as H

M = (H.FW / "music.c").read_text()
PROG = r'''
#include "lvgl.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define use_log(...)
#define MAX_REC 16
#define THUMB_N 92
#define THUMB_R 18
#define THUMB_INSET 10
#define THUMB_GAP 16
#define PG_RECENT 2
#define portMAX_DELAY 0
#define xSemaphoreTake(...)
#define xSemaphoreGive(...)
#define inter_semibold_17 lv_font_montserrat_14
#define lv_font_montserrat_22 lv_font_montserrat_14
static long long esp_timer_get_time(void) { return 0; }
@TYPE@
static struct { mrec_t rec[MAX_REC]; int nrec; bool rec_never, fresh_rec; } D, *s_d = &D;
static lv_obj_t *s_rec_list, *s_rec_sub, *s_rec_img[MAX_REC]; static char s_rec_ids[MAX_REC][12], s_rec_img_id[MAX_REC][16];
static int MADE, SUBS; static void rec_cb(lv_event_t *e) {} static void hide(lv_obj_t *o, bool h) {}
static lv_obj_t *label(lv_obj_t *p, const lv_font_t *f, uint32_t c, const char *t) { lv_obj_t *l = lv_label_create(p); lv_label_set_text(l, t); return l; }
static lv_obj_t *one_line(lv_obj_t *l, int w) { return l; } static lv_obj_t *box(lv_obj_t *p, int w, int h, int r, uint32_t c) { return lv_obj_create(p); }
static lv_obj_t *list_card(lv_obj_t *l, bool t, lv_event_cb_t cb, void *u) { MADE++; lv_obj_t *c = lv_obj_create(l); lv_obj_create(c); lv_label_create(c); lv_label_create(c); return c; }
static lv_obj_t *ui_card_lead(lv_obj_t *c) { return lv_obj_get_child(c, 0); } static void ui_card_set_lead(lv_obj_t *c, int px) {}
static lv_obj_t *ui_card_main_label(lv_obj_t *c) { return lv_obj_get_child(c, 1); } static lv_obj_t *ui_card_sub_label(lv_obj_t *c) { return lv_obj_get_child(c, 2); }
static void ui_card_set_main(lv_obj_t *c, const char *t) { lv_label_set_text(ui_card_main_label(c), t); } static void ui_card_set_sub(lv_obj_t *c, const char *t) { SUBS++; lv_label_set_text(ui_card_sub_label(c), t); }
static void thumb_set(lv_obj_t *i, const char *id) {} static void equalizer(lv_obj_t *c) {}
static void music_rec_line(char *o, size_t n, const char *k, const char *r, const char *a) { snprintf(o, n, "%s %s", k, a); }
@KEY@
#define EXT_RAM_BSS_ATTR
static int s_cur, SCROLL;
#define lv_obj_get_scroll_y(o) SCROLL
@FILL@
static bool STILL = true; static bool nav_still(void) { return STILL; } static int LOCKS, RING; static bool s_open = true, FRESH; static lv_obj_t *s_panel;
static void bsp_display_lock(int t) { LOCKS++; } static void bsp_display_unlock(void) {} static bool ring_cache_fresh(void) { return FRESH; } static void ring_cache_warm(void) { RING++; FRESH = true; }
static void tail(void)
{
@TAIL@
}
static void fill(void) { while (!rec_fill()) { } }
int main(void)
{
    lv_init(); lv_display_create(466, 466); s_panel = lv_screen_active(); s_rec_list = lv_obj_create(s_panel); lv_label_create(s_rec_list); s_rec_sub = lv_label_create(s_rec_list);
    fill(); assert(lv_obj_get_child_count(s_rec_list) == 3 && !MADE);                    /* none: the line that says so, once */
    lv_obj_t *none = lv_obj_get_child(s_rec_list, 2); fill(); assert(lv_obj_get_child(s_rec_list, 2) == none); D.rec_never = true; fill(); assert(strstr(lv_label_get_text(lv_obj_get_child(s_rec_list, 2)), "Mac"));
    D.nrec = 3; for (int i = 0; i < 3; i++) { snprintf(D.rec[i].id, 12, "id%d", i); snprintf(D.rec[i].title, 64, "t%d", i); strcpy(D.rec[i].kind, "Album"); strcpy(D.rec[i].ago, "5 min"); snprintf(D.rec[i].art, 16, "a%d", i); }
    fill(); assert(MADE == 3); SUBS = 0; lv_obj_t *c = lv_obj_get_child(s_rec_list, 3); fill(); assert(MADE == 3 && !SUBS);   /* the same list: nothing */
    strcpy(D.rec[1].ago, "6 min"); fill(); assert(MADE == 3 && SUBS == 1 && lv_obj_get_child(s_rec_list, 3) == c && !strcmp(lv_label_get_text(ui_card_sub_label(c)), "Album 6 min"));
    D.rec[0].playing = true; fill(); assert(MADE == 6); strcpy(D.rec[0].room, "A"); fill(); assert(MADE == 9); strcpy(D.rec[2].room, "B"); fill(); assert(MADE == 9);   /* (a room is shown only where it plays) */
    strcpy(D.rec[2].title, "new"); fill(); assert(MADE == 12); strcpy(D.rec[2].art, "z"); fill(); assert(MADE == 15 && !strcmp(s_rec_img_id[2], "z")); D.nrec = 2; fill(); assert(MADE == 17 && lv_obj_get_child_count(s_rec_list) == 4);
    /* what isn't seen, last: never while something moves, and it isn't forgotten */
    strcpy(D.rec[1].title, "x"); D.fresh_rec = true; STILL = false; tail(); assert(MADE == 17 && !RING && D.fresh_rec);
    STILL = true; LOCKS = 0; tail(); assert(MADE == 18 && RING == 1 && D.fresh_rec && LOCKS == 2); tail(); assert(MADE == 19 && !D.fresh_rec && LOCKS == 3); tail(); assert(LOCKS == 3);   /* a card a round, the lock let go in between; nothing due: not taken */
    /* another list comes in the middle: from its first card, none twice, none left over */
    D.nrec = 3; strcpy(D.rec[2].id, "id2"); D.fresh_rec = true; tail(); tail(); assert(MADE == 21 && s_rec_half); strcpy(D.rec[0].title, "first"); tail(); assert(MADE == 22 && lv_obj_get_child_count(s_rec_list) == 3); tail(); tail(); assert(MADE == 24 && !D.fresh_rec && lv_obj_get_child_count(s_rec_list) == 5);
    /* scrolled into it: the rest of the same list still comes in, another one waits */
    strcpy(D.rec[0].title, "again"); D.fresh_rec = true; tail(); assert(s_rec_half); s_cur = PG_RECENT; SCROLL = 50; tail(); assert(MADE == 26); strcpy(D.rec[1].title, "other"); tail(); assert(MADE == 26 && D.fresh_rec); SCROLL = 0; while (D.fresh_rec) tail(); assert(MADE == 29 && lv_obj_get_child_count(s_rec_list) == 5);
    /* the screen was given back and built anew (music_freed): the same list, all its cards again */
    lv_obj_delete(s_rec_list); s_rec_half = false; s_rec_list = lv_obj_create(s_panel); lv_label_create(s_rec_list); s_rec_sub = lv_label_create(s_rec_list); fill(); assert(MADE == 32 && lv_obj_get_child_count(s_rec_list) == 5);
    printf("ok"); return 0;
}
'''


class RestWork(unittest.TestCase):
    def test_nothing_while_anything_moves(self):
        t = H.func(M, "void music_tick(void)")
        gate = t.index("if (s_panel && s_open && !nav_still()) return;")
        self.assertLess(t.index("take_song_pic();"), gate)      # a cover under a finger, and a held ring's last value: as before
        self.assertLess(t.index("send_volume("), gate)
        for w in ("take_pics();", "now_fill();", "ctrl_fill();", "spk_fill();", "rec_fill()", "ring_cache_warm();"):
            self.assertLess(gate, t.index(w), w)
        self.assertLess(t.index("now_fill();"), t.index("rec_fill()"))   # the page that's seen comes first

    @unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
    def test_the_same_cards_stay(self):
        t = H.func(M, "void music_tick(void)")
        tail = t[t.index("    if (s_d->fresh_rec && s_panel"):t.rindex("}")]
        logic = (H.FW / "music_logic.c").read_text()
        typ = re.search(r"typedef struct \{[^}]*\} mrec_t;", M)[0]
        prog = PROG.replace("@TYPE@", typ).replace("@KEY@", H.func(logic, "uint32_t music_pic_key(const char *s)") + H.func(M, "static uint32_t rec_key(void)")).replace("@TAIL@", tail)
        prog = prog.replace("@FILL@", M[M.index("static void rec_card(int i)"):M.index("static int room_index(")])
        self.assertEqual(H.run(prog), "ok")

    def test_a_sign_in_is_written_to_flash_when_nothing_moves(self):
        k, m = (H.FW / "live_kit.c").read_text(), (H.FW / "mailcal.c").read_text()
        for f, head in ((k, "void live_kit_tick(void)"), (m, "static void flash_tick(void)")):
            b = H.func(f, head)
            self.assertRegex(b, r"if \(!atomic_load\(&s_erase\w*\)[^\n]*!nav_still\(\)\) return;")   # (an erase, and what is waited for, at once)
            self.assertLess(b.index("nav_still()"), b.index("nvs_open("))
        self.assertIn("!atomic_load(&s_count_due) && !nav_still()", m)


if __name__ == "__main__":
    unittest.main()
