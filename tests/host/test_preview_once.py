"""A drawing's small picture is enlarged once, into the bubble's own parts, and the picture itself is decoded over it; LVGL
never scales one as it draws (Puffs, 30 Dec: Messages scrolled at 11 fps, not 27-32, right after a full screen closed on its
small picture). With nothing at its size in memory the small one shows as it is. nav.c's and draw.c's own code in real LVGL
(drawings_host.py)."""
import re
import unittest

import drawings_host as D
import lvgl_host as H

FIVE = "for (int i = 1; i <= 5; i++) { you(); draw(i * 1000); lands(i % 2 == 0); swipe(); tick(12); puffs(); } "
SCROLL = '''watch_draws(s_chat_list); int most = lv_obj_get_scroll_top(s_chat_list) + lv_obj_get_scroll_bottom(s_chat_list); s_finger = true;
    for (int go = 0; go < 4; go++) for (int y = 0; y <= most; y += 90) { lv_obj_scroll_to_y(s_chat_list, go & 1 ? y : most - y, LV_ANIM_OFF); frame(); tick(1); } s_finger = false; '''


@unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
class Once(unittest.TestCase):
    def test_no_scaled_draw_in_a_scroll(self):   # five drawings, four times end to end, every look on the way
        for name, before in (("room", ""), ("let go", "nav_chat_media_drop_all(); "), ("no room for any", "nav_chat_media_drop_all(); room(150, 100); "),
                             ("room for one", "nav_chat_media_drop_all(); room(330, 120); ")):
            o = D.run(FIVE + before + SCROLL + 'printf("scaled %d of %d\\n", scaled, images);')
            n = re.search(r"scaled (\d+) of (\d+)", o)
            self.assertEqual(n[1], "0", name)
            self.assertGreater(int(n[2]), 100, name)   # (it does count)

    def test_the_count_sees_one(self):   # the program before: LVGL's stretch
        n = (H.FW / "nav.c").read_text()
        self.assertNotIn("LV_IMAGE_ALIGN_STRETCH", n)
        o = D.run('you(); draw(1000); lands(false); nav_chat_media_drop_all(); swipe(); lv_image_set_inner_align(s_camcards[0].small_im, LV_IMAGE_ALIGN_STRETCH); watch_draws(s_chat_list); frame(); printf("scaled %d\\n", scaled > 0);')
        self.assertIn("scaled 1\n", o)

    def test_small_then_enlarged_then_its_picture(self):
        for moving in ("false", "true"):
            o = D.run(f'''s_say = true; you(); draw(4660); lands({moving}); nav_chat_media_drop_all(); rows("under"); printf("glass %d\\n", on_glass(0)); s_slow = true; int d0 = decodes; size_t h0 = s_held; s_peak = 0; swipe();
    tick(1); rows("closed"); printf("glass %d decoded %d\\n", on_glass(0), decodes - d0); s_slow = false; tick(4); rows("read"); printf("glass %d decoded %d more %d\\n", on_glass(0), decodes - d0, (int)(s_held - h0 + 464 * 464 * 2) / 1024);''')
            self.assertIn("\nunder Y D1=4660s\nglass 4660\n", o)       # small, as it is, in the bubble's middle
            self.assertIn("\nclosed Y D1=4660e\nglass 4660 decoded 0\n", o)   # at the first look after it closed
            self.assertRegex(o, r"\nread Y D1=4660\nglass 4660 decoded 1 more \d+\n")
            self.assertIn("bubble picture made over its preview", o)

    def test_never_two_in_memory(self):   # its picture goes into the enlarged one's own parts
        o = D.run('''you(); draw(4660); lands(false); nav_chat_media_drop_all(); swipe(); size_t bare = s_held; s_slow = true; tick(1); size_t soft_ = s_held; s_slow = false; s_peak = 0; tick(4);
    printf("soft %d whole %d peak %d\\n", (int)(soft_ - bare) / 1024, (int)(s_held - bare) / 1024, (int)(s_peak - bare) / 1024);''')
        soft, whole, peak = map(int, re.search(r"soft (\d+) whole (\d+) peak (\d+)", o).groups())
        self.assertEqual(soft, whole)
        self.assertLessEqual(peak, whole + 1)   # (and its JPEG, a few bytes here)

    def test_let_go_while_its_picture_is_read(self):   # the pixels stay the reader's till it's done; nothing kept, nothing freed twice
        o = D.run('''you(); draw(4660); lands(false); nav_chat_media_drop_all(); swipe(); size_t bare = s_held; s_slow = true; tick(1); media_pic_t m; char id[16]; id_of(1, id, 16);
    printf("lend %d again %d\\n", nav_chat_drawing_lend(id, &m), nav_chat_drawing_lend(id, &m)); nav_chat_media_drop_all(); memset(m.p[1], 0, 100); tick(4); rows("gone");
    printf("its %d\\n", nav_chat_drawing_lent(id, &m, true)); rows("after"); nav_chat_media_drop_all(); printf("left %d\\n", (int)(s_held - bare));''')
        self.assertIn("lend 1 again 0\n", o)
        self.assertIn("its 0\n", o)
        self.assertRegex(o, r"\nafter Y D1=4660e\n")   # (a fresh one, made at the look between)
        self.assertIn("left 0\n", o)

    def test_deleted_while_its_picture_is_read(self):
        o = D.run('''you(); draw(500); lands(false); swipe(); tick(12); lv_obj_clean(s_chat_list); size_t was = s_held; you(); draw(4660); lands(false); nav_chat_media_drop_all(); swipe(); s_slow = true; tick(1); media_pic_t m; char id[16]; id_of(2, id, 16); printf("lend %d\\n", nav_chat_drawing_lend(id, &m));
    lv_obj_clean(s_chat_list); printf("its %d left %d\\n", nav_chat_drawing_lent(id, &m, true), (int)(s_held - was));''')
        self.assertIn("lend 1\nits 0 left 0\n", o)

    def test_nothing_read_while_it_moves(self):
        o = D.run(FIVE + '''nav_chat_media_drop_all(); int d0 = decodes; s_finger = true; lv_obj_scroll_to_y(s_chat_list, 0, LV_ANIM_OFF); tick(12); rows("moving"); printf("decoded %d\\n", decodes - d0); s_finger = false; tick(8); rows("still");''')
        self.assertRegex(o, r"\nmoving Y D1=1000e P .*\ndecoded 0\nstill Y D1=1000 P ")

    def test_no_room(self):   # the small one stays; room again: enlarged, then its picture
        o = D.run('''you(); draw(4660); lands(false); nav_chat_media_drop_all(); swipe(); room(200, 150); tick(40); rows("tight"); printf("glass %d\\n", on_glass(0)); room(1500, 900); tick(20); rows("room");''')
        self.assertIn("\ntight Y D1=4660s\nglass 4660\nroom Y D1=4660\n", o)

    def test_its_edges_stay_its_colour(self):   # what's outside the shape never darkens the enlarged one
        o = D.run('''you(); draw(0xffff); lands(false); nav_chat_media_drop_all(); swipe(); s_slow = true; tick(1); int bad = 0; for (int i = 0; i < 4; i++) { media_part_t q = media_part(i, CAMCARD_IW, CAMCARD_H, s_bubble_r, CHAT_TAIL_OUT);
    uint16_t *p = (uint16_t *)s_camcards[0].pic.p[i]; uint8_t *a = s_camcards[0].pic.p[i] + q.w * q.h * 2; for (int n = 0; n < q.w * q.h; n++) if ((!q.alpha || a[n]) && p[n] != 0xffff) bad++; } printf("bad %d\\n", bad);''')
        self.assertIn("bad 0\n", o)


class Harness(unittest.TestCase):   # tools/harness/gallery_talk.py, on Puffs' own lines of 30 Dec
    @classmethod
    def setUpClass(cls):
        import importlib.util
        sp = importlib.util.spec_from_file_location("gt", H.FW.parents[1] / "tools/harness/gallery_talk.py")
        cls.G = importlib.util.module_from_spec(sp)
        sp.loader.exec_module(cls.G)

    def test_slow_scrolls(self):
        def l(up, fps, n=33, ms=3346):
            return f"2026-12-30 19:10:19 +{up}s messages scroll: {fps} fps, 205 kpx/fr ({n} frames in {ms} ms, max 106 ms, first 90 ms; render 2866 ms: draw 2853, flush wait 13), gap 133 ms\n"
        b = "2026-12-30 19:10:00 +430s drawing bubbles: 1 2, 0 lost\n"
        self.assertEqual(self.G.scroll_wrong(b + l(445, 9.9) + l(450, 28.4)), ["1 of 2 Messages scrolls with drawings in it ran under 20 fps (slowest 9.9)"])
        self.assertEqual(self.G.scroll_wrong(b + l(445, 27.1) + l(446, 9.9, 2, 200)), [])   # (a nudge)
        self.assertEqual(len(self.G.scroll_wrong(b + l(663, 11.3, 4, 355))), 1)          # four frames, and all of them slow: 30 Dec
        self.assertEqual(self.G.scroll_wrong(l(445, 9.9)), [])                         # no drawing in it
        self.assertEqual(self.G.scroll_wrong(b + l(5, 9.9)), [])                       # started again: none now


if __name__ == "__main__":
    unittest.main()
