"""Messages gives a picture back once it's a screen out of view (slow memory fell to 75-176 KB free in talks about a drawing),
the sent ones as the drawings, and has it again before it's in view. nav.c's, draw.c's and gallery_talk.c's own code in real
LVGL, every KB counted (drawings_host.py)."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

import drawings_host as D
import lvgl_host as H

FW = H.FW
# five changes in one talk: the picture you talk about, your words, the drawing, Puffs' words
TALK = '''size_t base = s_held; for (int i = 1; i <= 5; i++) { sent(i * 100); you(); draw(i * 1000); lands(i % 2 == 0); swipe(); tick(12); puffs(); scroll_newest(); tick(12); check(); }
#define KB(x) ((int)((x) - base) / 1024)
'''


@unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
class GivenBack(unittest.TestCase):
    def test_memory_at_each_step(self):
        o = D.run(TALK + '''to(span()); tick(12); check(); printf("rest %d drawings %d sent %d\\n", KB(s_held), count(false), count(true));
    int most = 0, y1 = span(); for (int y = y1; y >= 0; y -= 120) { to(y); tick(8); check(); if (KB(s_held) > most) most = KB(s_held); }
    printf("most %d bare %d black %d far %d lost %d\\n", most, bare, black, kept_far, lost);
    nav_chat_media_drop_all(); printf("none %d drawings %d sent %d\\n", KB(s_held), count(false), count(true));''')
        rest = [int(x) for x in re.search(r"rest (\d+) drawings (\d+) sent (\d+)", o).groups()]
        most = int(re.search(r"most (\d+)", o)[1])
        none = [int(x) for x in re.search(r"none (\d+) drawings (\d+) sent (\d+)", o).groups()]
        self.assertIn(" bare 0 black 0 far 0 lost 0\n", o)       # stopped anywhere: all in view at their size, nothing kept a screen away
        self.assertEqual(none[1:], [0, 0])
        self.assertLessEqual(none[0], 120)                        # ten small ones, 11 KB each
        self.assertLessEqual(rest[0] - none[0], 2 * 218 + 2 * 164)
        self.assertLessEqual(most - none[0], 3 * 218 + 2 * 164)
        print(f"\n  five drawings: {rest} at rest, {most} KB at most while scrolling, {none[0]} KB with all let go")

    def test_closed_keeps_only_the_small_ones(self):   # 31 Dec: up to three pictures of 217 KB stayed while memory allowed
        o = D.run(TALK + '''to(span()); tick(20); s_say = true; int had = count(false); s_v[SHEET_CHAT] = 0; lv_obj_add_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN); camcards_closed();
    printf("closed %d of %d KB %d\\n", count(false), had, KB(s_held)); tick(20); printf("rest %d\\n", count(false));
    camcards_prefetch(); int big = count(false), d0 = decodes; s_v[SHEET_CHAT] = 1; lv_obj_remove_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN); bare = black = 0; check(); printf("opens %d bare %d black %d read %d\\n", big, bare, black, decodes - d0);
    int n = 0; while (n < 40) { bool all = true; for (int k = 0; k < CAMCARDS; k++) if (s_camcards[k].clip && !nav_chat_off(s_camcards[k].clip)) all &= camcard_px(k) && !s_camcards[k].soft; if (all) break; tick(1); n++; } printf("sharp %d lost %d\\n", n < 40, lost);
    for (int i = 0; i < DRAWS; i++) s_d[i].ram = true; s_v[SHEET_CHAT] = 0; lv_obj_add_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN); int in = count(false); camcards_closed(); printf("only in memory %d\\n", in > 0 && count(false) == in);''')
        had, kb = map(int, re.search(r"closed 0 of (\d+) KB (\d+)", o).groups())
        self.assertGreater(had, 0)
        self.assertLessEqual(kb, 120)                             # the small ones alone
        self.assertIn("rest 0\n", o)
        self.assertRegex(o, r"opens [1-9]\d* bare 0 black 0 read 0\n")   # at their size as it opens, nothing read for the slide
        self.assertIn("sharp 1 lost 0\n", o)
        self.assertIn("only in memory 1\n", o)                   # no SD card had taken them: nowhere to read them from

    def test_low_memory_keeps_only_those_in_view(self):   # Puffs' own: the largest piece under DRAW_PIC_FLOOR
        o = D.run(TALK + '''to(span()); room(700, 170); tick(20); check(); int on = 0; for (int k = 0; k < CAMCARDS; k++) on += s_camcards[k].clip && !nav_chat_off(s_camcards[k].clip); for (int k = 0; k < 8; k++) on += s_mine[k].b && !nav_chat_off(s_mine[k].b);
    printf("held %d in view %d KB %d\\n", count(false) + count(true), on, KB(s_held)); for (int y = span(); y >= 0; y -= 100) { to(y); tick(8); check(); } printf("bare %d black %d far %d lost %d\\n", bare, black, kept_far, lost);''')
        held, on, kb = map(int, re.search(r"held (\d+) in view (\d+) KB (\d+)", o).groups())
        self.assertEqual(held, on)
        self.assertIn("bare 0 black 0 far 0 lost 0\n", o)
        print(f"\n  memory low: {held} pictures, {kb} KB")

    def test_fast_back_and_forth(self):   # a finger, 90 px every 33 ms, looks among them: never black, nothing read, nothing lost, none kept far
        o = D.run(TALK + '''to(span()); tick(12); int d0 = decodes, y1 = span(); bare = black = kept_far = lost = 0; size_t top = 0; s_finger = true; watch_draws(s_chat_list);
    for (int go = 0; go < 6; go++) for (int y = 0; y <= y1; y += 90) { lv_obj_scroll_to_y(s_chat_list, go & 1 ? y : y1 - y, LV_ANIM_OFF); T += 33; draw_tick(); frame(); check(); if (s_held > top) top = s_held; }
    printf("black %d lost %d read %d scaled %d most %d\\n", black, lost, decodes - d0, scaled, KB(top)); s_finger = false; tick(12); bare = kept_far = 0; check(); printf("still bare %d far %d read %d\\n", bare, kept_far, decodes - d0 > 0);
    rows("rows"); mines("mines");''')
        m = re.search(r"black (\d+) lost (\d+) read (\d+) scaled (\d+) most (\d+)", o)
        self.assertEqual(m.groups()[:4], ("0", "0", "0", "0"))
        self.assertLessEqual(int(m[5]), 3 * 218 + 2 * 164 + 218 + 120)
        self.assertIn("still bare 0 far 0 read 1\n", o)

    def test_a_small_scroll_there_and_back_takes_no_turns(self):   # between NEAR and FAR nothing happens
        o = D.run(TALK + '''to(span()); tick(20); int d0 = decodes, y1 = span(); s_say = true; for (int i = 0; i < 20; i++) { to(y1 - (i & 1) * 60); tick(6); check(); } s_say = false; printf("read %d lost %d\\n", decodes - d0, lost);''')
        self.assertLessEqual(int(re.search(r"read (\d+) lost 0", o)[1]), 2)

    def test_its_own_picture_comes_back(self):   # each its own, sharp again once it's still
        o = D.run(TALK + '''nav_chat_media_drop_all(); mines("gone"); for (int y = span(); y >= 0; y -= 100) { to(y); tick(12); for (int k = 0; k < 8; k++) if (s_mine[k].b && !nav_chat_off(s_mine[k].b) && (!s_mine[k].sharp || mine_shows(k) != (k + 1) * 100)) printf("wrong %d\\n", k); } puts("done");''')
        self.assertIn("gone S1=100s S2=200s S3=300s S4=400s S5=500s\n", o)
        self.assertNotIn("wrong", o)
        self.assertIn("done", o)

    def test_sent_let_go_or_deleted_while_its_picture_is_read(self):
        o = D.run('''sent(50); tick(2); lv_obj_clean(s_chat_list); s_mine_n = 0; size_t base = s_held; sent(100); tick(4); lv_obj_t *row = lv_obj_get_child(s_chat_list, 0); gallery_talk_mine_room(); s_slow = true; tick(4); media_pic_t m; uint32_t id = s_mine[0].id;
    printf("lend %d", mine_lend(id, &m)); printf(" again %d\\n", mine_lend(id, &m)); gallery_talk_mine_room(); memset(m.p[1], 0, 100); printf("its %d\\n", mine_lent(id, &m, true, true)); mines("now");
    tick(4); mines("soft"); mine_lend(id, &m); lv_obj_delete(row); printf("deleted its %d left %d\\n", mine_lent(id, &m, true, true), (int)(s_held - base));''')
        self.assertIn("lend 1 again 0\nits 0\nnow S1=100s\nsoft S1=100e\ndeleted its 0 left 0\n", o)


class Rule(unittest.TestCase):
    def test_far_and_near(self):
        with tempfile.TemporaryDirectory() as t:
            (Path(t) / "t.c").write_text('''#include <stdio.h>
#include "draw_logic.h"
#define F DRAW_PIC_FLOOR
int main(void) { size_t big = 900 * 1024, low = 170 * 1024, b = 217 * 1024, p = 78 * 1024;
    draw_pic_t a[4] = { { 1, 1, 9 }, { 1, 0, 8, true }, { 1, 0, 7 }, { 0 } };
    printf("%u %u ", draw_pic_drop(a, 4, 3, big, F), draw_pic_drop(a, 4, 3, low, F));   // the far one, room or not
    a[1] = (draw_pic_t){ 1, 1, 8, true }; printf("%u ", draw_pic_drop(a, 4, 3, big, F));   // seen wins
    a[1] = (draw_pic_t){ 0 };
    printf("%d%d%d%d%d\\n", draw_pic_near(a, 4, 3, 100, 2 * big, big, b, p), draw_pic_near(a, 4, 3, 300, 2 * big, big, b, p), draw_pic_near(a, 4, 2, 100, 2 * big, big, b, p), draw_pic_near(a, 4, 3, 100, 2 * big, F + 1, b, p), draw_pic_near(a, 4, 3, 100, F + b, big, b, p)); }''')
            subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", f"-I{FW}", f"{t}/t.c", str(FW / "draw_logic.c"), "-o", f"{t}/t"], check=True)
            self.assertEqual(subprocess.run([f"{t}/t"], capture_output=True, text=True).stdout, "2 2 0 10000\n")


if __name__ == "__main__":
    unittest.main()
