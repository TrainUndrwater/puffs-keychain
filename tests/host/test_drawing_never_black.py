"""A drawing's bubble has its picture as full screen slides away (30 Dec):
made from the picture decoded for full
screen before it opens, or, short of memory, a small one from it till the whole one is read. nav.c's and draw.c's own code
in real LVGL (drawings_host.py); s_slow holds the SD card's read back, as on Puffs (1.7 s)."""
import re
import sys
import unittest

import drawings_host as D
import lvgl_host as H

sys.path.insert(0, str(H.ROOT / "tools" / "harness"))
import gallery_talk as G


@unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
class NeverBlack(unittest.TestCase):
    def check(self, moving, room, whole):
        o = D.run(f'''s_say = true; s_live_call = true; you(); {room} draw(4660);
    lands({moving}); int up = decodes; rows("up"); s_slow = true; swipe(); rows("closed"); printf("glass %d\\n", on_glass(0)); tick(8); rows("soon"); printf("read %d\\n", decodes - up);
    s_slow = false; room(1500, 900); tick(12); rows("later"); printf("glass2 %d\\n", on_glass(0));''')
        s = "" if whole else "s"
        self.assertIn(f"\nup Y D1=4660{s}\nclosed Y D1=4660{s}\nglass 4660\n", o)   # behind full screen already, then seen
        self.assertRegex(o, rf"\nsoon Y D1=4660{'' if whole else 'e'}\nread 0\n")   # (the small one enlarged, once)
        self.assertIn("\nlater Y D1=4660\nglass2 4660\n", o)
        self.assertIn(f"drawing 1: full view closed, bubble bare 0 ms, {'whole' if whole else 'small'}\n", o)
        self.assertEqual(G.bubbles(o), [])
        return o

    def test_room(self):
        o = self.check("false", "", True)
        self.assertNotIn("bubble picture made", o)   # decoded once: never read from the SD card for it

    def test_moving(self):
        self.check("true", "", True)

    def test_tight(self):
        o = self.check("false", "room(420, 330);", False)
        self.assertEqual(o.count("bubble picture made over its preview"), 1)

    def test_moving_keeps_its_second_frame_buffer(self):   # room for the bubble, not for both: it still moves full screen
        self.check("true", "room(1100, 900);", False)

    def test_scrolled_back_or_let_go(self):   # the four-back one, its picture gone: small till it's read
        o = D.run('''for (int i = 1; i <= 4; i++) { you(); draw(i * 1000); lands(false); swipe(); tick(12); }
    nav_chat_media_drop_all(); rows("gone"); s_slow = true; lv_obj_scroll_to_y(s_chat_list, 0, LV_ANIM_OFF); tick(8); rows("back"); printf("glass %d\\n", on_glass(0));''')
        self.assertIn("\ngone Y D1=1000s Y D2=2000s Y D3=3000s Y D4=4000s\n", o)
        self.assertIn("\nback Y D1=1000e Y D2=2000s Y D3=3000s Y D4=4000s\nglass 1000\n", o)

    def test_waits_with_its_tiles_while_it_decodes(self):   # never a dark bubble before full screen either
        o = D.run('you(); draw(1000); atomic_store(&s_pending, s_last); event(s_last, DE_PICTURE, DRAW_OK); s_pending_ms = now_ms(); tick(5); rows("decoding");')
        self.assertIn("decoding Y D1=wait\n", o)

    def test_no_leak(self):   # every picture given back with its rows
        o = D.run('you(); draw(500); lands(false); swipe(); tick(12); lv_obj_clean(s_chat_list); size_t was = s_held; draw(1000); lands(false); swipe(); tick(12); printf("held %d\\n", s_held > was); lv_obj_clean(s_chat_list); printf("left %d\\n", (int)(s_held - was));')
        self.assertIn("held 1\nleft 0\n", o)

    def test_black_is_logged_and_flagged(self):   # no memory even for the small one: said, and the harness calls it
        o = D.run('s_say = true; you(); draw(1000); lands(false); camcards_release(true); camcard_small_free(0); s_slow = true; swipe(); tick(8); s_slow = false; tick(12); rows("end");')
        ms = int(re.search(r"drawing 1: full view closed, bubble bare (\d+) ms, whole", o).group(1))
        self.assertGreater(ms, 300)
        self.assertEqual(len(G.bubbles(o)), 1)


class Harness(unittest.TestCase):
    def test_flags(self):
        self.assertEqual(G.bubbles("drawing 2: full view closed, bubble bare 300 ms, small"), [])
        self.assertEqual(len(G.bubbles("drawing 2: full view closed, bubble bare 912 ms, whole\ndrawing 3: full view closed, bubble bare 10000 ms, black")), 2)


if __name__ == "__main__":
    unittest.main()
