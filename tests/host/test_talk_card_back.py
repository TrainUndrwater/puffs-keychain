"""31 Dec: two more turns pushed a talk's place card off the screen, and the slow drag that went looking for it (from y 81 to 104) pulled
Messages down. Now the card comes back whole when the talk ends, and where bubbles are a drag scrolls them first."""
import ctypes
import pathlib
import re
import subprocess
import tempfile
import unittest

import lvgl_host as H

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
NAV = (FW / "nav.c").read_text()

SRC = r"""
#include <stdio.h>
#include <stdlib.h>
#include "lvgl.h"
#define CHAT_PAD_TOP_MIN 66
#define CHAT_PAD_BOTTOM_MIN 40
static int64_t g_us = 5000000;
#define esp_timer_get_time() g_us
static lv_obj_t *s_chat_list;
static bool s_live_call;
#define CHAT_H 466
static void ui_glide_lift(lv_obj_t *o) { (void)o; }
static int ui_glide_off(lv_obj_t *o) { (void)o; return 0; }
static void scroll_newest(void) { lv_obj_update_layout(s_chat_list); lv_obj_scroll_to_y(s_chat_list, 100000, LV_ANIM_OFF); lv_obj_scroll_by_bounded(s_chat_list, 0, 0, LV_ANIM_OFF); }
"""
MAIN = r"""
static uint8_t buf[466 * 40 * 2];
static void shown(lv_display_t *d, const lv_area_t *a, uint8_t *p) { (void)a; (void)p; lv_display_flush_ready(d); }
static lv_obj_t *row(int h) { lv_obj_t *o = lv_obj_create(s_chat_list); lv_obj_remove_style_all(o); lv_obj_set_size(o, 400, h); return o; }
static int top(lv_obj_t *o) { lv_area_t a; lv_obj_update_layout(s_chat_list); lv_obj_get_coords(o, &a); return a.y1; }
int main(int c, char **v)
{
    lv_init(); lv_display_t *d = lv_display_create(466, 466); lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, shown);
    s_chat_list = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(s_chat_list); lv_obj_set_size(s_chat_list, 466, 466);
    lv_obj_set_flex_flow(s_chat_list, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_top(s_chat_list, 66, 0); lv_obj_set_style_pad_bottom(s_chat_list, 40, 0);
    row(900); lv_obj_t *card = row(250);
    for (int i = 2; i < c; i++) row(atoi(v[i]));
    if (atoi(v[1])) lv_obj_scroll_to_y(s_chat_list, atoi(v[1]), LV_ANIM_OFF); else scroll_newest();
    const int was = top(card);
    s_talk_card = card;
    talk_card_back();
    const int is = top(card);
    follow(); row(40); follow();
    const int kept = top(card);
    g_us += 4000000; s_talk_card = NULL; s_card_held = false; scroll_newest();
    printf("%d %d %d\n", was, is, kept);
    return 0;
}
"""


class CardBack(unittest.TestCase):
    @unittest.skipUnless(H.available(), "no LVGL here")
    def test_whole_and_stays(self):
        i = NAV.index("static void talk_card_back(void)\n{")
        src = SRC + "static lv_obj_t *s_talk_card; static lv_obj_t *s_card_row; static bool s_talk_place = true, s_card_held;\n" + NAV[i:NAV.index("\n}\n", NAV.index("static void follow(void)\n{", i)) + 3] + MAIN
        go = lambda *a: [int(x) for x in H.run(src, args=[str(x) for x in a]).split()]  # noqa: E731
        was, now, kept = go(0, 120, 180, 60)          # two more turns and "Call ended" under it: it had gone up
        self.assertLess(was, 0)
        self.assertEqual((now, kept), (66, 66))
        was, now, _ = go(0, 60)                       # all in view: nothing moves
        self.assertEqual(was, now)
        was, now, _ = go(300, 120, 180, 60)           # reading older ones: nothing moves
        self.assertGreater(was, 466)
        self.assertEqual(was, now)

    def test_only_a_talks_place_and_only_at_its_end(self):
        self.assertIn("if (s_live_call) { s_talk_card = row; s_talk_place = place_is_json(json); }", NAV)
        self.assertIn("else { follow(); talk_card_back(); }", NAV)
        self.assertIn("if (on) { s_talk_card = NULL; s_card_held = false; scroll_newest(); }", NAV)


SHOW = r"""
int main(int c, char **v)
{
    lv_init(); lv_display_t *d = lv_display_create(466, 466); lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, shown);
    s_chat_list = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(s_chat_list); lv_obj_set_size(s_chat_list, 466, 466);
    lv_obj_set_flex_flow(s_chat_list, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_top(s_chat_list, 66, 0); lv_obj_set_style_pad_bottom(s_chat_list, 140, 0);
    s_live_call = true;
    row(900); scroll_newest(); lv_obj_t *card = row(atoi(v[1]));       // 260 px are free above the bar
    s_talk_card = card;
    turn_newest(); follow();
    printf("%d %d ", top(card), s_card_held);
    row(60); follow();                                // more of the same answer
    printf("%d ", top(card));
    if (c > 2) { s_card_held = false; lv_obj_scroll_by(s_chat_list, 0, 700, LV_ANIM_OFF); int y = top(card); row(60); follow(); printf("%d\n", top(card) == y); return 0; }   // a finger scrolled up
    row(30); follow();                                // "Call ended", the talk's end
    s_live_call = false; follow(); talk_card_back();
    printf("%d ", top(card));
    s_live_call = true;
    lv_obj_t *you = row(60); turn_newest();           // your next words
    printf("%d %d\n", top(you) + 60, s_card_held);
    return 0;
}
"""


class CardArrives(unittest.TestCase):
    """31 Dec: a card taller than the room above the talk's bar was shown from its bottom, its map cut off"""
    def go(self, *a):
        i = NAV.index("static void talk_card_back(void)\n{")
        src = SRC.replace("BOTTOM_MIN 40", "BOTTOM_MIN 140").replace("static void scroll_newest(void) {", "static void chat_show_row(lv_obj_t *row);\nstatic void scroll_newest(void) { lv_obj_update_layout(s_chat_list); chat_show_row(lv_obj_get_child(s_chat_list, -1)); }\nstatic void unused(void) {") \
            + "static lv_obj_t *s_talk_card; static lv_obj_t *s_card_row; static bool s_talk_place = true, s_card_held;\n" + H.func(NAV, "static void chat_show_row(lv_obj_t *row)") \
            + NAV[i:NAV.index("\n}\n", NAV.index("static void turn_newest(void)", i)) + 3] + MAIN[:MAIN.index("int main(")] + SHOW
        return [int(x) for x in H.run(src, args=[str(x) for x in a]).split()]

    @unittest.skipUnless(H.available(), "no LVGL here")
    def test_tall_stays_at_its_top_till_you_speak(self):
        arrived, held, words, ended, you, after = self.go(360)
        self.assertEqual((arrived, held), (66, 1))      # its top under the status bar
        self.assertEqual((words, ended), (66, 66))      # more words, "Call ended", the end: it stays
        self.assertAlmostEqual(you, 326, delta=1)       # your next words: just above the bar, as ever
        self.assertEqual(after, 0)

    @unittest.skipUnless(H.available(), "no LVGL here")
    def test_short_as_before(self):
        arrived, held, words, *_ = self.go(200)
        self.assertAlmostEqual(arrived + 200, 326, delta=1)     # whole, just above the bar
        self.assertEqual(held, 0)
        self.assertEqual(words, arrived - 60)                   # and what's said next goes under it

    @unittest.skipUnless(H.available(), "no LVGL here")
    def test_a_finger_has_the_say(self):
        self.assertEqual(self.go(360, 1)[-1], 1)
        self.assertIn("if (finger) s_card_held = false;", NAV)

    @unittest.skipUnless(H.available(), "no LVGL here")
    def test_your_words_and_the_answer_are_followed(self):
        """31 Dec: your bubble stayed half under the talk's bar after a long answer"""
        i = NAV.index("static void talk_card_back(void)\n{")
        body = r"""
int main(int c, char **v)
{
    lv_init(); lv_display_t *d = lv_display_create(466, 466); lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, shown);
    s_chat_list = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(s_chat_list); lv_obj_set_size(s_chat_list, 466, 466);
    lv_obj_set_flex_flow(s_chat_list, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_top(s_chat_list, 66, 0); lv_obj_set_style_pad_bottom(s_chat_list, 140, 0);
    s_live_call = true;
    row(900); lv_obj_t *said = row(400); turn_newest();
    lv_obj_scroll_by(s_chat_list, 0, 130, LV_ANIM_OFF);                      // the list isn't at its end
    lv_obj_t *you = row(60); lv_obj_update_layout(s_chat_list); turn_newest();
    printf("%d ", top(you) + 60);
    lv_obj_t *card = row(360); s_talk_card = card; turn_newest();            // a card right after your bubble
    printf("%d %d ", top(card), s_card_held);
    lv_obj_t *ans = row(60); turn_newest(); follow();                        // Puffs' answer lets go of it
    printf("%d %d ", top(ans) + 60, s_card_held);
    for (int h = 90; h <= 210; h += 30) { lv_obj_set_height(ans, h); follow(); lv_obj_update_layout(s_chat_list); follow(); }
    printf("%d ", top(ans) + 210);
    s_card_held = true; s_card_row = said; follow();                         // held, but not on the glass
    printf("%d ", s_card_held);
    s_live_call = false; talk_card_back();
    printf("%d\n", top(card));
    return 0;
}
"""
        src = SRC.replace("BOTTOM_MIN 40", "BOTTOM_MIN 140").replace("static void scroll_newest(void) {", "static void chat_show_row(lv_obj_t *row);\nstatic void scroll_newest(void) { lv_obj_update_layout(s_chat_list); chat_show_row(lv_obj_get_child(s_chat_list, -1)); }\nstatic void unused(void) {") \
            + "static lv_obj_t *s_talk_card; static lv_obj_t *s_card_row; static bool s_talk_place = true, s_card_held;\n" + H.func(NAV, "static void chat_show_row(lv_obj_t *row)") \
            + NAV[i:NAV.index("\n}\n", NAV.index("static void turn_newest(void)", i)) + 3] + MAIN[:MAIN.index("int main(")] + body
        got = [int(x) for x in H.run(src).split()]
        self.assertAlmostEqual(got[0], 326, delta=1)
        self.assertEqual(got[1:3], [66, 1])
        self.assertAlmostEqual(got[3], 326, delta=1)
        self.assertEqual(got[4], 0)
        self.assertAlmostEqual(got[5], 326, delta=1)
        self.assertEqual(got[6:], [0, 66])
        for f in ("void nav_chat_live_you(const char *all, bool faint)", "void nav_chat_live_wave(void)", "void nav_chat_weather(const char *json)", "static void start_reply(void)"):
            self.assertIn("turn_newest();", H.func(NAV, f))

    def test_wired(self):
        self.assertIn("turn_newest();", H.func(NAV, "void nav_chat_live_you(const char *all, bool faint)"))
        w = H.func(NAV, "void nav_chat_weather(const char *json)")
        self.assertIn("if (s_live_call) turn_newest();", w)
        self.assertIn("if (s_live_call && !s_card_held) ui_glide_go_newest(", NAV)     # up there smoothly


class Practice(unittest.TestCase):
    def test_nothing_real_or_kept(self):
        f = H.func(NAV, "static bool place_talk(int k)")
        self.assertIn("live_busy() || talk_busy() || (!s_ptalk_step && s_turn != TURN_NONE)) return false;", f)
        for no in ("chat_save", "nav_chat_end", "nav_chat_live_saved", "live_start", "live_chat_press"):
            self.assertNotIn(no, f)
        self.assertIn("Example Cafe", f)
        self.assertIn("lv_obj_delete(o)", f)


class DragOnTheBubbles(unittest.TestCase):
    def test_scrolls_first(self):
        so = pathlib.Path(tempfile.mkdtemp()) / "d.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(FW / "drag_logic.c"), "-lm"], check=True)
        c = ctypes.CDLL(str(so))
        c.drag_pull_is_app.restype = ctypes.c_bool
        band = int(re.search(r"#define CHAT_PAD_TOP_MIN (\d+)", NAV).group(1))
        closes = lambda y, scrolled: c.drag_pull_is_app(y, band, True, scrolled)  # noqa: E731
        for y in (81, 101, 104):                      # the three that meant the list
            self.assertFalse(closes(y, 700))
            self.assertTrue(closes(y, 0))             # already at its very top
        for y in (13, 14, 17, 22, 27, 54, 59):        # the pulls that meant it
            self.assertTrue(closes(y, 700))
        t = NAV[NAV.index("static void pull_down_tick(lv_timer_t *t)"):]
        self.assertIn("s_pd.scroller = s_chat_list;", t[:t.index("\n}\n")])


if __name__ == "__main__":
    unittest.main()
