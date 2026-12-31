"""A drawing lands at the bottom, and its picture is there when you scroll back (owner, 22 Dec 1:29 PM: "it's still
having issues showing the generated picture at the bottom of the screen; right now it's in line with the request ...
the picture isn't always appearing when scrolling; sometimes it takes a few seconds to actually pop within the black
space that it was occupying").

Landing: no row while it draws (the pill says "Drawing"); once it's ready its bubble is the newest row at the end of
the chat, whatever came after its old row (a drawing tried again), words still coming in or not; then the chat goes to
it and full screen opens. Closing leaves it where it landed. The real camcard_to_bottom and drawing_turn_end from
nav.c, run in real LVGL.

Scrolling back: the DRAW_PIC_KEEP most recently seen drawings keep their decoded pictures in PSRAM while its largest
free block stays at DRAW_PIC_FLOOR (draw_logic.c draw_pic_drop, compiled and run here); only a picture let go is read
from the SD card and decoded again, and each return is logged "back on screen in X ms (cached / decoded)"."""
import pathlib
import re
import subprocess
import tempfile
import unittest

import lvgl_host as H

FW = H.FW
N = (FW / "nav.c").read_text()
D = (FW / "draw.c").read_text()
LG = (FW / "draw_logic.h").read_text()
body = H.func


# ---- landing: the real functions, in real LVGL
LAND = r"""#include "lvgl.h"
#include <stdio.h>
#include <stdbool.h>
static uint8_t fb[64 * 64 * 2];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { lv_display_flush_ready(d); }
static lv_obj_t *s_chat_list, *s_live;
static bool s_live_call;
static enum { TURN_NONE, TURN_LISTENING, TURN_REPLYING } s_turn;
static struct { lv_obj_t *clip; } s_camcards[2];
static int solids, dots_ended, regroups;
static void live_solid(void) { solids++; }
static void reply_dots_end(void) { dots_ended++; s_live = NULL; }
static void regroup(void) { regroups++; }
""" + body(N, "static void drawing_turn_end(void)") + body(N, "static void camcard_to_bottom(int k)") + r"""
static lv_obj_t *row(void) { lv_obj_t *o = lv_obj_create(s_chat_list); lv_obj_set_size(o, 40, 10); return o; }
static lv_obj_t *card(int k)   // a drawing's row: row > box > clip, as card_make makes it
{
    lv_obj_t *r = row(), *c = lv_obj_create(r);
    s_camcards[k].clip = lv_obj_create(c);
    return r;
}
static int last(void) { return (int)lv_obj_get_child_count(s_chat_list) - 1; }
int main(void)
{
    lv_init();
    lv_display_t *d = lv_display_create(64, 64);
    lv_display_set_buffers(d, fb, NULL, sizeof(fb), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush);
    s_chat_list = lv_obj_create(lv_screen_active());
    // 1. tried again in a call: its old row (the failure) up by the request, the call's rows after it, Puffs still talking
    row(); lv_obj_t *r = card(0); row(); row();
    s_live_call = true; s_turn = TURN_REPLYING; s_live = row();
    camcard_to_bottom(0);
    printf("retry_in_call index %d last %d turn %d solids %d dots %d\n", (int)lv_obj_get_index(r), last(), (int)s_turn, solids, dots_ended);
    // 2. the next words come in a new bubble under it; then another landing: already last, nothing moves
    row();
    camcard_to_bottom(0);
    printf("again index %d last %d\n", (int)lv_obj_get_index(r), last());
    // 3. you're still speaking in the call: your turn is left alone (no second bubble of your words), it still goes last
    s_turn = TURN_LISTENING; solids = dots_ended = 0;
    camcard_to_bottom(0);
    printf("listening index %d last %d turn %d solids %d\n", (int)lv_obj_get_index(r), last(), (int)s_turn, solids);
    // 4. out of a call, an answer still typing: nothing ended, it goes last all the same
    s_live_call = false; s_turn = TURN_REPLYING; s_live = row(); solids = dots_ended = 0;
    lv_obj_t *r1 = card(1); row(); row();
    camcard_to_bottom(1);
    printf("talk index %d last %d turn %d solids %d dots %d\n", (int)lv_obj_get_index(r1), last(), (int)s_turn, solids, dots_ended);
    return 0;
}
"""


@unittest.skipUnless(H.available(), "LVGL isn't linked here")
class LandsLast(unittest.TestCase):
    out = None

    @classmethod
    def setUpClass(cls):
        cls.out = dict((l.split()[0], l.split()[1:]) for l in H.run(LAND).splitlines())

    def kv(self, name):
        v = self.out[name]
        return {v[i]: int(v[i + 1]) for i in range(0, len(v), 2)}

    def test_retry_in_a_call_goes_last(self):
        r = self.kv("retry_in_call")
        self.assertEqual(r["index"], r["last"])
        self.assertEqual(r["turn"], 0)   # Puffs' turn ended: its next words start a bubble under the drawing
        self.assertEqual((r["solids"], r["dots"]), (1, 1))

    def test_already_last_stays(self):
        r = self.kv("again")
        self.assertEqual(r["index"], r["last"])

    def test_your_words_left_alone(self):
        r = self.kv("listening")
        self.assertEqual(r["index"], r["last"])
        self.assertEqual(r["turn"], 1)   # TURN_LISTENING kept
        self.assertEqual(r["solids"], 0)

    def test_out_of_a_call(self):
        r = self.kv("talk")
        self.assertEqual(r["index"], r["last"])
        self.assertEqual((r["turn"], r["solids"], r["dots"]), (2, 0, 0))


class EveryPathLandsLast(unittest.TestCase):
    """Each way a drawing comes into the chat goes through camcard_show(k, true), which puts it last (camcard_to_bottom)
    and scrolls to it, the first time it shows: in a call or not (live.c, talk.c, live_tools.c and the Mac's 'L' frame
    all start one with draw_start), full screen first, the bubble first (no room for full screen), a failure, "Tap to
    show the drawing", one tried again (hidden while it draws again, so it lands again)."""

    def test_show_lands_once(self):
        show = body(N, "static void camcard_show(int k, bool land)")
        self.assertIn("if (land && !was) { camcard_to_bottom(k); scroll_newest(); }", show)

    def test_to_bottom_never_held_back(self):
        tb = body(N, "static void camcard_to_bottom(int k)")
        self.assertIn("lv_obj_move_to_index(row, -1);", tb)
        self.assertNotIn("s_turn != TURN_NONE ||", tb)   # (22 Dec 1:29 PM: words coming in kept it where it was asked for)
        self.assertNotIn("s_live ||", tb)

    def test_each_path(self):
        self.assertIn("camcard_show(k, true);", body(N, "void nav_chat_drawing_placeholder(const char *id)"))   # full screen first
        self.assertIn("camcard_show(k, true);   // a drawing lands once its picture is whole", body(N, "static void camcard_take(int k, media_pic_t *m)"))   # bubble first
        self.assertIn("camcard_show(k, true);", body(N, "void nav_chat_drawing_noroom(const char *id)"))   # "Tap to show"
        st = body(N, "void nav_chat_drawing_state(const char *id, int state, const char *words)")
        self.assertIn("if (failed) camcard_show(k, true);", st)
        # drawn again: waiting at the bottom with its ring, so it lands last again
        self.assertIn("s_wait_clip = s_camcards[k].clip;\n            camcard_to_bottom(k);", st)
        self.assertIn("else if (landed && s_camcards[k].shown) { camcard_to_bottom(k); scroll_newest(); }", st)

    def test_no_row_while_drawing(self):
        t = body(D, "void draw_tick(void)")
        self.assertIn("if (d.st == DC_NONE || d.drop) continue;", t)   # the waiting bubble, kept last by chat_row
        self.assertIn("if (d.st == DC_PICTURE && !card_ready(d.seq)) continue;", t)

    def test_card_never_waits_for_a_turn(self):
        c = body(N, "static bool card_make(")
        self.assertIn("if (drawing) drawing_turn_end();\n    else if (s_turn != TURN_NONE", c)
        self.assertIn("lv_obj_t *row = chat_row(KIND_CARD);", c)   # appended: the last row

    def test_closing_leaves_it(self):
        cl = body(N, "void nav_chat_drawing_closed(const char *id)")
        for gone in ("camcard_to_bottom", "move_to_index"):
            self.assertNotIn(gone, cl)

    def test_one_draw_start_for_every_path(self):
        for f, s in (("live.c", "draw_start_change("), ("talk.c", "draw_start_anim(dr,"), ("live_tools.c", "draw_start(a.c)")):
            self.assertIn(s, (FW / f).read_text(), f)
        self.assertEqual(N.count("card_make(id, subject, \"\", when, false, true)"), 1)

    def test_history_holds_no_drawing(self):   # the saved chat is "T / Y / C / W" lines only: no request-time slot
        save = body(N, "static void chat_save(const char *you, const char *claude)")
        self.assertNotIn("draw", save)


# ---- the pictures kept for scrolling back
PICS = r"""#include <stdio.h>
#include <string.h>
#include "draw_logic.h"
#define K DRAW_PIC_KEEP
#define F DRAW_PIC_FLOOR
static int fails;
static void check(int ok, const char *what) { if (!ok) { printf("FAIL %s\n", what); fails++; } }
int main(void)
{
    size_t room = F + 1, tight = F - 1;
    // three kept, room: nothing goes
    draw_pic_t a[8] = { { 1, 1, 50 }, { 1, 0, 40 }, { 1, 0, 30 } };
    check(draw_pic_drop(a, 8, K, room, F) == 0, "three kept");
    // a fourth: the least recently seen off the glass goes
    draw_pic_t b[8] = { { 1, 1, 50 }, { 1, 0, 40 }, { 1, 0, 10 }, { 1, 0, 30 } };
    check(draw_pic_drop(b, 8, K, room, F) == 1u << 2, "fourth: the oldest goes");
    // under the floor: one more, the oldest left off the glass; never one on it
    check(draw_pic_drop(a, 8, K, tight, F) == 1u << 2, "under the floor: the oldest off the glass");
    draw_pic_t c[8] = { { 1, 1, 5 }, { 1, 1, 6 } };
    check(draw_pic_drop(c, 8, K, tight, F) == 0, "on the glass: kept even under the floor");
    draw_pic_t e[8] = { { 1, 1, 5 }, { 1, 1, 6 }, { 1, 1, 7 }, { 1, 1, 8 } };
    check(draw_pic_drop(e, 8, K, room, F) == 0, "four on the glass: all kept");
    // a take makes room for itself: keep - 1 others
    check(draw_pic_drop(a, 8, K - 1, (size_t)-1, 0) == 1u << 2, "a take: room for one more");
    // the scroll: drawing 0 in view, 1 above it; scroll up to 1 and back down to 0 with room: no decode either way
    draw_pic_t s[8] = { { 1, 1, 100 }, { 0, 0, 0 } };
    s[1] = (draw_pic_t){ 1, 0, 90 };    // 1 decoded earlier, now off the glass
    s[0].seen = 0; s[1].seen = 1; s[1].at = 200;   // scrolled up
    check(draw_pic_drop(s, 8, K, room, F) == 0, "scrolled up: 0 kept");
    s[0].seen = 1; s[0].at = 300; s[1].seen = 0;   // back down
    check(draw_pic_drop(s, 8, K, room, F) == 0 && s[0].px, "scrolled back: 0 from the cache, no decode");
    // the same with PSRAM tight: the one off the glass goes (it decodes when it's back)
    check(draw_pic_drop(s, 8, K, tight, F) == 1u << 1, "tight: the one off the glass goes");
    // nothing held: nothing to drop, under the floor or not
    draw_pic_t z[8] = { { 0 } };
    check(draw_pic_drop(z, 8, K, tight, F) == 0, "none held");
    if (!fails) printf("ok\n");
    return 0;
}
"""


class PicturesKept(unittest.TestCase):
    def test_policy(self):
        with tempfile.TemporaryDirectory() as d:
            src, exe = pathlib.Path(d) / "t.c", pathlib.Path(d) / "t"
            src.write_text(PICS)
            subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", f"-I{FW}", str(src), str(FW / "draw_logic.c"), "-o", str(exe)], check=True)
            self.assertEqual(subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.strip(), "ok")

    def test_sizes(self):
        self.assertIn("#define DRAW_PIC_KEEP  3", LG)
        self.assertIn("#define DRAW_PIC_FLOOR (300 * 1024)", LG)

    def test_look_keeps_and_honours_the_floor(self):
        look = body(N, "bool nav_chat_drawing_look(char *want, size_t n)")
        self.assertNotIn("if (!seen && camcard_px(k)) camcard_drop_px(k);", look)   # no longer gone the moment it's off the glass
        self.assertIn("unsigned drop = draw_pic_drop(c, CAMCARDS, DRAW_PIC_KEEP, largest, DRAW_PIC_FLOOR);", look)
        self.assertIn("size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);", look)
        self.assertIn("if (off_held) {", look)   # (PSRAM asked only while one is kept off the glass)
        # a decode is asked for only when it has no picture: one kept comes back from the cache, nothing to decode
        self.assertIn("if (seen && !px && s_camcards[k].dstate == DC_PICTURE && want && !want[0]) strlcpy(want, s_camcards[k].id, n);", look)

    def test_two_drawings_dont_take_turns(self):
        take = body(N, "static void camcard_take(int k, media_pic_t *m)")
        self.assertIn("if (!s_camcards[k].drawing) { for (int j = 0; j < CAMCARDS; j++) if (j != k) camcard_drop_px(j); }", take)
        self.assertIn("draw_pic_drop(c, CAMCARDS, DRAW_PIC_KEEP - 1, SIZE_MAX, 0);", take)
        self.assertIn("if (j != k && !s_camcards[j].drawing) camcard_drop_px(j);", take)   # videos' still go

    def test_back_on_screen_lines(self):
        look = body(N, "bool nav_chat_drawing_look(char *want, size_t n)")
        self.assertIn('use_log("drawing %s: back on screen in 0 ms (cached)", s_camcards[k].id + 4);', look)
        self.assertIn("else if (back && !px && s_camcards[k].dstate == DC_PICTURE) {", look)
        self.assertIn("s_camcards[k].back_us = now;", look)
        self.assertIn("back on screen without its picture, asked", look)
        self.assertIn("if (bsp_display_lock(20) != ESP_OK) { missed++; return false; }", look)   # scrolling held it: the look waits a frame
        self.assertIn("else s_camcards[k].back_us = 0;", look)   # gone again before it came: no line
        take = body(N, "static void camcard_take(int k, media_pic_t *m)")
        self.assertIn('use_log("drawing %s: back on screen in %d ms (decoded)", s_camcards[k].id + 4, (int)((now - s_camcards[k].back_us) / 1000));', take)
        self.assertIn("if (!s_camcards[k].shown) s_camcards[k].on_glass = true;", take)   # landing: no "back" line

    def test_still_given_back(self):
        # full screen lets them go; Messages hiding keeps the drawings' within DRAW_PIC_KEEP and PSRAM's floor (22 Dec 5:34 PM)
        self.assertIn("nav_chat_drawing_drop_all();", body(D, "static int full_show(uint32_t seq, bool reveal)"))
        rel = body(N, "static void camcards_release(bool all)   // display lock held")
        self.assertIn("if (all || !s_camcards[k].drawing) camcard_drop_px(k);", rel)
        self.assertIn("draw_pic_drop(c, CAMCARDS, DRAW_PIC_KEEP, largest, DRAW_PIC_FLOOR);", rel)
        self.assertIn("camcards_release(true);", N[N.index("void nav_chat_media_drop_all(void)"):])
        self.assertIn("nav_chat_media_drop_all();", body(D, "static bool card_pic_alloc(media_pic_t *m, int r)"))   # no room: all go


if __name__ == "__main__":
    unittest.main()
