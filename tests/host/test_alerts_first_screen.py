"""28 Dec: a pull to Alerts makes the cards of the first screen, the rest once it's still, one a step (a pull waited ~200 ms
for all 12). The real code out of watch.c in real LVGL, against the same list with every card made at once: the same length,
the same places and the same pixels in every frame, however soon it is scrolled, cleared, added to or closed."""
import re
import unittest

import lvgl_host as H

W = (H.FW / "watch.c").read_text()


def cut(a, b):
    i = W.index(a)
    return W[i:W.index(b, i)]


PROG = r"""
#include "lvgl.h"
#include "src/core/lv_obj_private.h"
#include "src/draw/lv_draw_private.h"
#include "src/display/lv_display_private.h"
#include "src/core/lv_refr_private.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include "ui_card.h"
#include "ui_status.h"
#include "watch.h"
#define EXT_RAM_BSS_ATTR
#define MALLOC_CAP_SPIRAM 0
#define portMAX_DELAY 0
#define LV_SYMBOL_BIN LV_SYMBOL_TRASH
static uint32_t T; static uint32_t tick(void) { return T; }
static int64_t esp_timer_get_time(void) { return T * 1000LL; }
static int locked, room = 1; static size_t freeb = 0; static int live;   // live: PSRAM pieces held
static void *heap_caps_malloc(size_t n, int c) { if (!room) return NULL; live++; return malloc(n); }
static void *heap_caps_aligned_alloc(size_t a, size_t n, int c) { live++; void *p = NULL; posix_memalign(&p, a, n); return p; }
static void heap_caps_free(void *p) { live--; free(p); }
static size_t heap_caps_get_free_size(int c) { return freeb; }
static size_t heap_caps_get_largest_free_block(int c) { return freeb; }
static int s_mu; static void xSemaphoreTake(int m, int d) { if (locked++) puts("LOCKED TWICE"); } static void xSemaphoreGive(int m) { locked--; }
static bool screen_pass_running(void) { return false; } static void split_watch(lv_obj_t *o, bool c) {}
static bool over_gradient(void) { return false; } static void ui_backdrop_text_shadow(lv_obj_t *l) {}
static char logged[1 << 20]; static void use_log(const char *f, ...) { va_list a; va_start(a, f); size_t n = strlen(logged); vsnprintf(logged + n, sizeof(logged) - n, f, a); va_end(a); strcat(logged, "\n"); }
LV_FONT_DECLARE(inter_semibold_17); LV_FONT_DECLARE(inter_semibold_24); LV_FONT_DECLARE(inter_regular_23); LV_FONT_DECLARE(inter_semibold_15); LV_FONT_DECLARE(inter_bold_28);
@@DATA@@
static struct { witem_t items[MAX_ITEMS]; int n; } s_d;
static const char *alert_age(int m, int64_t at, char *b, size_t n) { snprintf(b, n, "%d min ago", m); return b; }
static bool is_test_alert(const char *id) { return !strncmp(id, "test-", 5); }
static void card_free_cb(lv_event_t *e) { free(lv_event_get_user_data(e)); } static void card_cb(lv_event_t *e) {}
static void ui_sheet_title(lv_obj_t *o) {}   // its fade: test_sheet_title.py
static void list_page_cb(lv_event_t *e) {} static void ui_back_button(lv_obj_t *h, const void *f, uint32_t c, const char *t, void *cb, void *u, lv_obj_t **l) {}
typedef enum { W_NONE, W_LIST } wview_t; static wview_t s_view; static lv_obj_t *s_list; static int s_list_page = 3, s_filled_page = -1;
static bool s_card_busy; static struct { lv_obj_t *c; } s_cd; static bool moving; static bool list_moving(void) { return moving; }
#define COL_DEL 0xFF3B30
#define CARD_W 386
#define CARD_GAP UI_CARD_GAP
#define AW_TILE_UP 20
#define SLOT_WIDE LV_OBJ_FLAG_USER_1
@@CODE@@
static uint16_t scr[466 * 466], buf[466 * 40];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) {
    int w = lv_area_get_width(a);
    for (int y = a->y1; y <= a->y2; y++) memcpy(scr + y * 466 + a->x1, p + (y - a->y1) * lv_draw_buf_width_to_stride(w, LV_COLOR_FORMAT_RGB565), w * 2);
    lv_display_flush_ready(d); }
static void fill(void) {   // list_fill's Alerts page
    s_filled_page = 3; s_view = W_LIST; rest_free(); lv_obj_clean(s_list);
    xSemaphoreTake(s_mu, 0); page_title(s_list, "Alerts", false); alert_cards(s_list); xSemaphoreGive(s_mu); cards_bake(); }
static void frame(void) { lv_obj_invalidate(s_list); lv_refr_now(NULL); }
static const char *WORDS[] = { "Mail", "Are we still on for Tuesday?", "A longer one that has to go over two whole lines of the card, or even three of them",
    "Caf\xc3\xa9 at 8\nand a second line\n", "It goes on and on and on. It asks nothing and is sent nowhere, but the card must cut it after three lines and dots, which is what "
    "everyone sees when a long mail comes in and its first words are the ones that matter most to them. Reply by Friday?", "x", "" };
static void some(int n, unsigned seed) {
    srand(seed); s_d.n = n;
    for (int i = 0; i < n; i++) { witem_t *w = &s_d.items[i]; memset(w, 0, sizeof(*w));
        snprintf(w->id, sizeof(w->id), "%s%u-%d", rand() % 5 ? "a" : "test-", seed, i);
        snprintf(w->title, sizeof(w->title), "%s%s", rand() % 6 ? "" : "[TEST] ", WORDS[rand() % 7]);
        snprintf(w->question, sizeof(w->question), "%s", rand() % 6 ? WORDS[rand() % 6] : w->title);
        snprintf(w->type, sizeof(w->type), "%s", (const char *[]){ "reply", "todo", "invite", "watch", "question" }[rand() % 5]); w->age = i * 7; } }
static uint16_t *shots[40]; static int ys[40], len;
static void once(bool all) { room = !all; fill(); room = 1; }   // all: every card at once (no room for the copies)
static int slots(void) { lv_obj_update_layout(s_list); int h = 0; for (uint32_t i = 0; i < lv_obj_get_child_count(s_list); i++) h = h * 31 + lv_obj_get_child(s_list, i)->coords.y1 * 7 + lv_obj_get_child(s_list, i)->coords.y2; return h; }
static int fling(bool keep, int step, int clear) {   // down the list from the very first frame, then back up. -> frames that differ
    int bad = 0; lv_obj_scroll_to_y(s_list, 0, LV_ANIM_OFF);
    for (int k = 0; k < 40; k++) {
        if (k == clear) lv_obj_delete(lv_obj_get_child(s_list, 1));   // the first card swiped away
        frame(); if (keep) memcpy(shots[k], scr, sizeof(scr)); else if (memcmp(shots[k], scr, sizeof(scr))) bad++;
        lv_obj_scroll_by_bounded(s_list, 0, k < 24 ? -step : step, LV_ANIM_OFF); }
    return bad; }
int main(void) {
    lv_init(); lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(466, 466); lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, buf, NULL, sizeof(buf), LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, flush);
    for (int i = 0; i < 40; i++) shots[i] = malloc(sizeof(scr));
    s_list = box(lv_layer_top(), 466, 466, 0, 0x101020); lv_obj_add_flag(s_list, LV_OBJ_FLAG_SCROLLABLE); lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_OFF); lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(s_list, UI_CONTENT_TOP, 0); lv_obj_set_style_pad_bottom(s_list, 90, 0);
    lv_display_add_event_cb(d, rest_refr_cb, LV_EVENT_REFR_START, NULL);
    int most = 0, lens = 0, places = 0, bad = 0, badc = 0, badb = 0, rest = 0;
    for (unsigned s = 0; s < 60; s++) {   // any alerts, any number
        some(s % 13, s); freeb = 0;
        once(true); if (s_rest_n) puts("NOT ALL MADE"); int a = slots(), al = lv_obj_get_scroll_bottom(s_list);
        int step = 40 + s * 9; fling(true, step, -1);
        once(false); int b = slots(), bl = lv_obj_get_scroll_bottom(s_list), made = s_d.n - s_rest_n; if (made > most) most = made; rest += s_rest_n;
        places += a != b; lens += al != bl; bad += fling(false, step, -1);
        freeb = 8 << 20; once(false); for (unsigned k = 0; k < s % 6; k++) { T += 40; lv_timer_handler(); }   // some of it made, some words already pictures
        badb += fling(false, step, -1); freeb = 0; cards_unshow(false);
        if (s_d.n > 1) { once(true); fling(true, step, 3); once(false); badc += fling(false, step, 3); }
    }
    printf("lengths off %d places off %d frames off %d after a clear %d with word pictures %d; most made %d, left %d\n", lens, places, bad, badc, badb, most, rest > 200);
    // one a step, only while still
    logged[0] = 0; some(12, 5); once(false); int n0 = s_rest_n; moving = true; for (int i = 0; i < 20; i++) { T += 20; lv_timer_handler(); } printf("moving made %d\n", n0 - s_rest_n);
    moving = false; int jump = 0, last = s_rest_n, steps = 0;
    while (s_rest_n && steps++ < 60) { T += 20; lv_timer_handler(); if (last - s_rest_n > 1) jump++; last = s_rest_n; }
    printf("steps %d of %d, more than one %d, copies held %d\n", steps, n0, jump, s_rest != NULL); printf("%s", logged);
    // a new alert while the rest is made: the old copies until the fill, then the new list exactly
    once(false); for (int i = 0; i < 4; i++) { T += 20; lv_timer_handler(); }
    memmove(&s_d.items[1], &s_d.items[0], 11 * sizeof(witem_t)); memset(&s_d.items[0], 0, sizeof(witem_t)); strcpy(s_d.items[0].id, "new"); strcpy(s_d.items[0].question, "The new one");
    for (int i = 0; i < 3; i++) { T += 20; lv_timer_handler(); }
    int dup = 0; for (uint32_t i = 1; i < lv_obj_get_child_count(s_list); i++) for (uint32_t j = 1; j < i; j++) {
        lv_obj_t *p = lv_obj_get_child(s_list, i), *q = lv_obj_get_child(s_list, j);
        if (lv_obj_get_child_count(p) > 1 && lv_obj_get_child_count(q) > 1) dup += !strcmp(lv_obj_get_user_data(lv_obj_get_child(p, 1)), lv_obj_get_user_data(lv_obj_get_child(q, 1))); }
    once(false); for (int i = 0; i < 80; i++) { T += 20; lv_timer_handler(); } int e = slots(); fling(true, 90, -1); once(true); printf("arrival: twice %d places off %d frames off %d first %s\n", dup, slots() != e, fling(false, 90, -1),
        (char *)lv_obj_get_user_data(lv_obj_get_child(lv_obj_get_child(s_list, 1), 1)));
    // closed halfway: nothing held, the list emptied, filled again at the next open
    freeb = 8 << 20; once(false); for (int i = 0; i < 4; i++) { T += 20; lv_timer_handler(); } int held = live;
    cards_unshow(false); s_view = W_NONE; int now = live; T += 20; lv_timer_handler(); printf("closed: held %d then %d, rows %d, page %d\n", held > 0, now, (int)lv_obj_get_child_count(s_list), s_filled_page);
    once(false); cards_unshow(false); s_view = W_NONE; once(false); int r1 = lv_obj_get_child_count(s_list); T += 1; lv_timer_handler(); printf("open again at once: rows %d %d\n", r1, (int)lv_obj_get_child_count(s_list));
    for (int i = 0; i < 80; i++) { T += 20; lv_timer_handler(); } cards_unshow(false); s_view = W_NONE; T += 20; lv_timer_handler(); printf("closed whole: rows %d held %d\n", (int)lv_obj_get_child_count(s_list), live);
    return 0; }
"""


def prog():
    code = "\n".join([H.func(W, "static lv_obj_t *label("), H.func(W, "static lv_obj_t *box("), H.func(W, "static lv_obj_t *on_gradient("), H.func(W, "static lv_obj_t *shadowed("),
                      H.func(W, "static void page_title("), cut("static uint32_t alert_colour(", "// the card's age:"),
                      cut("#define AW_TILE  ", "// The Alerts scroll's draw split"), cut("// The words of an alert's card", "// The same Watch-style alert card for another caller")])
    data = "\n".join(re.search(p, W, re.M)[0] for p in (r"^#define MAX_ITEMS.*", r"^typedef struct \{ char id\[24\].*witem_t;"))
    return PROG.replace("@@DATA@@", data).replace("@@CODE@@", code)


@unittest.skipUnless(H.available(), "LVGL's source isn't here")
class RealList(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.out = H.run(prog(), *(H.FW / f"inter_{f}.c" for f in ("semibold_17", "semibold_24", "regular_23", "semibold_15", "bold_28")))

    def test_same_length_places_and_pixels_in_every_frame(self):
        self.assertIn("lengths off 0 places off 0 frames off 0 after a clear 0 with word pictures 0;", self.out)
        self.assertNotIn("LOCKED TWICE", self.out)
        self.assertNotIn("NOT ALL MADE", self.out)   # no room for the copies: every card at once, as before

    def test_only_the_first_screen_is_made(self):
        self.assertLessEqual(int(re.search(r"most made (\d+)", self.out)[1]), 4)
        self.assertIn("left 1", self.out)

    def test_one_a_step_and_none_while_it_moves(self):
        self.assertIn("moving made 0", self.out)
        self.assertRegex(self.out, r"steps \d+ of \d+, more than one 0, copies held 0")
        self.assertRegex(self.out, r"alerts rest made: \d+ cards in \d+ ms, 0 of them as they came into view, all \d+ ms after the list")

    def test_a_new_alert_meanwhile(self):
        self.assertIn("arrival: twice 0 places off 0 frames off 0 first new", self.out)

    def test_closed_halfway_gives_everything_back(self):
        self.assertIn("closed: held 1 then 0, rows 0, page -1", self.out)
        self.assertRegex(self.out, r"open again at once: rows 13 13\n")   # the late clean leaves the new list alone
        self.assertIn("closed whole: rows 13 held 0", self.out)           # a whole list is kept, as before


class Wired(unittest.TestCase):
    def test_fill_and_frames(self):
        f = H.func(W, "static void list_fill(void)\n{")
        self.assertLess(f.index("rest_free();"), f.index("lv_obj_clean(s_list);"))
        self.assertIn("alert_cards(s_list);", f)
        self.assertIn("lv_display_add_event_cb(lv_display_get_default(), rest_refr_cb, LV_EVENT_REFR_START, NULL);", W)
        self.assertIn("rest_show();", H.func(W, "static bool pull_pic_take(void)"))
        self.assertIn("rest_drop();", H.func(W, "static void cards_unshow(bool keep)   //"))

    def test_the_wait_and_the_movement_are_two_lines(self):
        b = H.func(W, "void watch_pull_begin(void)")
        i = b.index('ui_meas_begin("now pull");')
        for before in ("nav_chat_bands_take();", "list_open(P_NOW);", "pull_pic_take();", 'use_log("now pull wait: %d ms before it moves (gradient %d, page %d, picture %d)",'):
            self.assertLess(b.index(before), i)
        self.assertLess(i, b.index("sw_apply(NULL, -466);"))


if __name__ == "__main__":
    unittest.main()
