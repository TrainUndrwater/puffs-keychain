"""31 Dec: Puffs' bubble as its words type out, the real functions on real LVGL. An answer ending in newlines had empty lines
under it; one opening like a heading ("Good news: ...") lost its words once the rest of the line came."""
import os
import pathlib
import subprocess
import unittest

import lvgl_host as H

ROOT = pathlib.Path(__file__).resolve().parents[2]
REV = os.environ.get("PUFFS_PAL_REV")     # an older commit, to see it fail there
NAV = subprocess.run(["git", "-C", str(ROOT), "show", f"{REV}:firmware/main/nav.c"], capture_output=True, text=True, check=True).stdout \
    if REV else (H.FW / "nav.c").read_text()
FMT = NAV[NAV.index("#define FMT_LINES"):NAV.index("static void row_delete(")]

SRC = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "chat_fmt_logic.h"
#define EXT_RAM_BSS_ATTR
#define ESP_LOGW(...) ((void)0)
#define esp_timer_get_time() 5000000LL
#define REPLY_DOTS_MAX_MS 90000
enum { KIND_YOU, KIND_PAL };
enum { CHAT_C_YOU, CHAT_C_PAL, CHAT_C_YOU_INK, CHAT_C_PAL_INK, CHAT_C_DOTS };
#define CHAT_TAIL_OUT 8
LV_FONT_DECLARE(inter_regular_26) LV_FONT_DECLARE(inter_semibold_26)
static lv_font_t s_chat_font;
static int s_bubble_r = 25, s_live_sents;
static lv_image_dsc_t s_tail_dsc[2];
static lv_obj_t *s_chat_list, *s_live, *s_live_dots;
static enum { TURN_NONE, TURN_LISTENING, TURN_REPLYING } s_turn;
static char s_live_text[640];
static size_t s_live_len, s_live_shown;
static float s_live_rate, s_live_carry;
static int64_t s_last_msg_ms, s_reply_ms;
static void tail_join(lv_obj_t *b, lv_obj_t *t) { (void)b; (void)t; }
static void regroup(void) { }
static void follow(void) { }
static void chat_touched(void) { }
static void reply_dots_end(void) { }
static bool reply_held(void) { return false; }
static bool ui_micro_text_shown(const char *t, int *n, bool b) { (void)t; (void)n; return b; }
static void dot_exec(void *o, int32_t v) { lv_obj_set_style_translate_y(o, v, 0); }
static lv_obj_t *chat_row(int k)
{
    (void)k;
    lv_obj_t *o = lv_obj_create(s_chat_list);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, 385, LV_SIZE_CONTENT);
    return o;
}
""" + "\n".join(l for l in NAV.split("\n") if l.startswith(("#define CHAT_PAD_H ", "#define CHAT_PAD_V ", "#define CHAT_LINE_GAP "))) \
    + "\n#define CHAT_BUBBLE_MAX 366\n" + "\n".join(H.func(NAV, f) for f in (
        "static lv_obj_t *box(lv_obj_t *parent", "static lv_obj_t *label(lv_obj_t *parent", "static lv_obj_t *bubble(const char *text, bool you)")) \
    + FMT + H.func(NAV, "static lv_obj_t *typing_dots_c(lv_obj_t *bub, uint32_t color, bool inset)") \
    + H.func(NAV, "static void live_show(void)") + H.func(NAV, "static void live_tick(void)") + r"""
int main(int c, char **v)   // step, then the answer's pieces: each typed out before the next comes
{
    lv_init();
    lv_display_create(466, 466);
    s_chat_font = inter_regular_26;
    s_chat_list = lv_obj_create(lv_screen_active());
    lv_obj_set_flex_flow(s_chat_list, LV_FLEX_FLOW_COLUMN);
    s_live = bubble("", false);
    lv_obj_add_flag(s_live, LV_OBJ_FLAG_HIDDEN);
    s_live_dots = typing_dots_c(lv_obj_get_parent(s_live), 0, true);
    char all[640] = "";
    for (int i = 2; i < c; i++) {
        strcat(all, v[i]);
        strcpy(s_live_text + s_live_len, v[i]);
        s_live_len += strlen(v[i]);
        s_live_rate = atoi(v[1]);
        for (int t = 0; t < 700 && s_live_shown < s_live_len; t++) { live_tick(); lv_obj_update_layout(s_chat_list); }
    }
    const char *t = lv_label_get_text(s_live);
    int lh = lv_font_get_line_height(&s_chat_font) + CHAT_LINE_GAP;
    printf("%d %d %d %d|%s", !strcmp(all, s_live_text) && s_live_shown == strlen(all), lv_obj_has_flag(s_live, LV_OBJ_FLAG_HIDDEN),
           (int)(lv_obj_get_height(lv_obj_get_parent(s_live)) - 2 * CHAT_PAD_V + CHAT_LINE_GAP) / lh, (int)lv_obj_get_child_count(lv_obj_get_parent(s_live)), t);
    return 0;
}
"""


@unittest.skipUnless(H.available(), "no LVGL here")
class PalBubble(unittest.TestCase):
    def shown(self, lines, text, *pieces):
        for step in (1, 4, 13, 40):
            got = H.run(SRC, H.FW / "chat_fmt_logic.c", H.FW / "inter_regular_26.c", H.FW / "inter_semibold_26.c", args=[step, *pieces])
            # the answer kept whole and all typed, its label seen, the bubble as high as its words, nothing else in it
            self.assertEqual(got, f"1 0 {lines} 1|{text}", (step, pieces))

    def test_no_empty_lines_under_an_answer(self):
        a = "They do, and it is a short walk from here."
        self.shown(2, a, a + "\n\n")
        self.shown(2, a, a, " \r\n\n ")
        b = "It is open until nine."
        self.shown(4, f"{a}\n\n{b}", a + "\n\n", b)       # the answer goes on: its own line breaks are all there
        self.shown(3, f"{a} {b}", a + " ", b)               # and the space between two pieces

    def test_an_opening_like_a_heading_keeps_its_words(self):
        a = "Good news: they do, and it is a short walk from here."
        self.shown(3, a, a)
        self.shown(3, a, a[:10], a[10:])

    def test_no_dent_in_the_first_line(self):
        a = "You are welcome, have a good walk!"
        self.shown(2, a, " " + a)
        you = H.func(NAV, "void nav_chat_live_you(const char *all, bool faint)")
        self.assertLess(you.index('all += strspn(all, " \\n");'), you.index("you_set(all)"))


if __name__ == "__main__":
    unittest.main()
