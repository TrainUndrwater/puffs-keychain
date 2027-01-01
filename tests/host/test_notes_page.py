"""The Cameras app's Notes page, 22 Dec, mockup notes-screen.png), laid out by real LVGL
from cameras_app.c's own code: the newest first, a long note readable to its end, a tap asks before deleting, Keep
keeps, Delete deletes that very line. NOTES_PPM=folder writes the pictures."""
import os
import unittest

import lvgl_host as H

APP = (H.FW / "cameras_app.c").read_text()
FONTS = ("inter_semibold_26.c", "inter_semibold_24.c", "inter_semibold_20.c", "inter_regular_21.c", "inter_regular_23.c",
         "ui_card.c", "ui_card_fmt.c", "house_notes_logic.c")


def program():
    a = APP.index("static char s_ask[")
    helpers = APP[APP.index("static lv_obj_t *label("):APP.index("static void set_dsc(")]
    refill = APP[APP.index("static void refill("):]
    helpers += "static void fill(int k);\n" + refill[:refill.index("\n}\n") + 3]
    return '''#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include "ui_card.h"
#include "house_notes_logic.h"
#define MALLOC_CAP_SPIRAM 0
#define heap_caps_malloc(n, c) malloc(n)
#define heap_caps_free free
#define PG_NOTES 0
LV_FONT_DECLARE(inter_semibold_26) LV_FONT_DECLARE(inter_semibold_20)
static lv_obj_t *s_page[1];
static void ui_sheet_title(lv_obj_t *o) {}   // its fade: test_sheet_title.py
static bool s_open = true;
static house_t s_h;
static int house_notes_copy(house_t *o) { *o = s_h; return o->n; }
static void house_notes_delete(const char *l) { for (int i = 0; i < s_h.n; i++) if (!strcmp(s_h.t[i], l)) { house_remove(&s_h, i); return; } }
static void ui_press_add_then(lv_obj_t *o, lv_event_cb_t cb, void *u) { lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, u); }
''' + helpers + APP[a:APP.index("#endif", a)] + '''
static void fill(int k) { lv_obj_clean(s_page[k]); fill_notes(s_page[k]); }
static uint8_t s_fb[466 * 466 * 2];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px) { lv_display_flush_ready(d); }
static const char *s_dir;
static void shot(const char *name)
{
    lv_obj_update_layout(s_page[0]);
    if (!s_dir) return;
    lv_obj_invalidate(lv_screen_active()); lv_refr_now(NULL);
    char p[300]; snprintf(p, sizeof p, "%s/%s.ppm", s_dir, name);
    FILE *f = fopen(p, "wb"); fprintf(f, "P6 466 466 255\\n");
    for (int i = 0; i < 466 * 466; i++) {
        int x = i % 466 - 233, y = i / 466 - 233; uint16_t c = ((uint16_t *)s_fb)[i];
        bool in = x * x + y * y < 233 * 233;
        fputc(in ? (c >> 11) << 3 : 230, f); fputc(in ? (c >> 5 & 63) << 2 : 230, f); fputc(in ? (c & 31) << 3 : 230, f);
    }
    fclose(f);
}
static void texts(lv_obj_t *o)   // every label seen, with whether its words fit it
{
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
    if (lv_obj_check_type(o, &lv_label_class)) {
        lv_area_t a, c; lv_obj_get_coords(o, &a);
        lv_obj_t *k = o; while (lv_obj_get_parent(k) != s_page[0]) k = lv_obj_get_parent(k);
        lv_obj_get_coords(k, &c);
        printf("%s|%d\\n", lv_label_get_text(o), a.y1 >= c.y1 + 8 && a.y2 <= c.y2 - 8);
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) texts(lv_obj_get_child(o, i));
}
static void show(const char *what) { printf("== %s\\n", what); lv_obj_update_layout(s_page[0]); texts(s_page[0]); shot(what); }
static void click(lv_obj_t *o) { lv_obj_send_event(o, LV_EVENT_CLICKED, NULL); lv_tick_inc(10); lv_timer_handler(); }
#define CARD(i) lv_obj_get_child(s_page[0], 1 + (i))   /* after the title */
int main(int c, char **v)
{
    if (c > 1) s_dir = v[1];
    lv_init();
    lv_display_t *d = lv_display_create(466, 466);
    lv_display_set_flush_cb(d, flush);
    lv_display_set_buffers(d, s_fb, NULL, sizeof s_fb, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
    lv_obj_t *pg = s_page[0] = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(pg); lv_obj_set_size(pg, 466, 466);
    lv_obj_set_style_pad_top(pg, 50, 0); lv_obj_set_style_pad_bottom(pg, 80, 0);
    lv_obj_set_flex_flow(pg, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(pg, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    fill(0); show("empty");
    house_add(&s_h, "Orange cat: lives next door, and comes over the back fence most nights around ten");
    house_add(&s_h, "White van: the gardener, Tuesday mornings");
    house_add(&s_h, "Robin: neighbor, brings the recycling in");
    fill(0); show("list");
    click(CARD(0)); show("ask");
    click(lv_obj_get_child(CARD(0), 3)); show("kept");
    click(CARD(1)); house_add(&s_h, "Sam: walks the dog at six");   // one more note arrives while it asks
    click(lv_obj_get_child(CARD(1), 4)); show("deleted");
    lv_obj_scroll_to_y(s_page[0], 150, LV_ANIM_OFF); click(CARD(2)); printf("scroll %d\\n", (int)lv_obj_get_scroll_y(s_page[0]));
    return 0;
}
'''


@unittest.skipUnless(H.available(), "no LVGL here")
class NotesPage(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        out = H.run(program(), *(H.FW / f for f in FONTS), args=[a for a in [os.environ.get("NOTES_PPM")] if a])
        cls.out, cls.p = out, {}
        for part in out.split("== ")[1:]:
            k, *rows = part.strip().split("\n")
            cls.p[k] = [tuple(r.rsplit("|", 1)) for r in rows if "|" in r]

    def words(self, k):
        return [t for t, _ in self.p[k]]

    def test_empty_says_how(self):
        self.assertEqual(self.words("empty")[:2], ["Notes", "No notes yet"])

    def test_newest_first_and_whole(self):
        w = self.words("list")
        self.assertEqual([w[1], w[3], w[5]], ["Robin", "White van", "Orange cat"])
        self.assertEqual(w[6], "Lives next door, and comes over the back fence most nights around ten")   # never cut to "..."
        self.assertTrue(all(ok == "1" for t, ok in self.p["list"][1:]), self.p["list"])

    def test_asks_then_keep_keeps(self):
        self.assertEqual(self.words("ask")[1:4], ['Delete "Robin"?', "Keep", "Delete"])
        self.assertTrue(all(ok == "1" for t, ok in self.p["ask"][1:]), self.p["ask"])
        self.assertEqual(self.words("kept"), self.words("list"))

    def test_deletes_the_one_it_asked_about(self):
        self.assertEqual(self.words("deleted")[1::2], ["Sam", "Robin", "Orange cat"])   # though the list had moved

    def test_stays_where_it_was_scrolled(self):
        self.assertRegex(self.out, r"scroll (?!0\b)\d+")


class Presence(unittest.TestCase):
    def test_third_page(self):
        self.assertIn("enum { PG_TODAY, PG_SET, PG_NOTES, PG_N };", APP)
        self.assertIn("if (k == PG_NOTES) fill_notes(s_page[k]);", APP)


if __name__ == "__main__":
    unittest.main()
