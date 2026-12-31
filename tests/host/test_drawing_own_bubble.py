"""Every drawing keeps its own bubble (30 Dec).


Stop pressed while a drawing was on its way put "Sending..." in; a waiting drawing stays under every new row, so the last row
was the drawing's, and that is the one the line's end took out: the first drawing gone, the line left, the changed drawing
where the first had been. Each step here is nav.c's and draw.c's own code in real LVGL (drawings_host.py)."""
import re
import sys
import unittest

import drawings_host as D
import lvgl_host as H

sys.path.insert(0, str(H.ROOT / "tools" / "harness"))
import gallery_talk as G

NAV = (H.FW / "nav.c").read_text()
SETTLE = "swipe(); tick(12);"
CLOSE = "s_v[SHEET_CHAT] = 0; camcards_closed(); lv_obj_add_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN); tick(4);"
OPEN = "s_v[SHEET_CHAT] = 1; lv_obj_remove_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN); scroll_newest(); tick(20);"


def seen(line):   # its rows, a drawing's small picture as good as its whole one here
    return re.sub(r"(=\d+)s", r"\1", line)


@unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
class OwnBubble(unittest.TestCase):
    def talk(self, moving):
        m = "true" if moving else "false"
        out = D.run(f'''s_say = true;
    s_live_call = true; you(); draw(1111); nav_chat_sending(true); rows("stop"); lands({m}); nav_chat_sending(false); puffs(); rows("first"); {SETTLE}
    s_live_call = false; tick(2); s_live_call = true; you(); draw(2222); rows("asked"); lands({m}); rows("up"); {SETTLE} rows("swiped");
    nav_chat_sending(true); nav_chat_sending(false); puffs(); rows("answered"); you(); draw(3333); nav_chat_sending(true); lands({m}); {SETTLE} nav_chat_sending(false); rows("again");
    s_live_call = false; tick(12); lv_obj_scroll_to_y(s_chat_list, 0, LV_ANIM_OFF); tick(12); rows("over"); {CLOSE} {OPEN} lv_obj_scroll_to_y(s_chat_list, 0, LV_ANIM_OFF); tick(12); scroll_newest(); tick(12); rows("reopened"); gal("gallery");
    printf("ids %d\\n", s_camcard_n);''')
        return out, {l.split(" ", 1)[0]: seen(l.split(" ", 1)[1]) for l in out.splitlines() if " " in l and not l.startswith("log")}

    def check(self, moving):
        out, o = self.talk(moving)
        drawings = lambda k: re.findall(r"D(\d+)=(\w+)", o[k])
        self.assertEqual(drawings("stop"), [("1", "wait")])
        self.assertEqual([i for i, _ in drawings("first")], ["1"])            # "Sending..." went, not the drawing
        self.assertNotIn("L", o["first"])                                      # ...and the line did go
        self.assertEqual(o["first"].split()[-1], "P")                          # the answer under it
        self.assertEqual(o["asked"].split()[-1], "D2=wait")                    # the change: a bubble of its own, last
        self.assertEqual([i for i, _ in drawings("up")], ["1", "2"])
        for k in ("swiped", "answered"):                                       # the first where it was, with its own picture
            self.assertEqual([i for i, _ in drawings(k)], ["1", "2"], k)
            self.assertEqual(drawings(k)[1], ("2", "2222"), k)
        self.assertLess(o["answered"].index("D1"), o["answered"].index("P"))
        for k in ("again", "over", "reopened"):
            self.assertEqual([i for i, _ in drawings(k)], ["1", "2", "3"], k)
            self.assertEqual(o[k].split(), "Y D1 P Y D2 P Y D3".replace("D1", o[k].split()[1]).replace("D2", o[k].split()[4]).replace("D3", o[k].split()[7]).split())
        self.assertEqual(drawings("again")[-1], ("3", "3333"))
        self.assertEqual(o["gallery"], "1111 2222 3333")                       # the Gallery's own files: none written over
        log = "\n".join(l[4:] for l in out.splitlines() if l.startswith("log drawing bubbles:"))
        self.assertIn("drawing bubbles: 1 2 3, 0 lost", log)
        self.assertEqual(G.bubbles(log), [])

    def test_still(self):
        self.check(False)

    def test_moving(self):
        self.check(True)

    def test_every_bubble_its_own_picture_as_you_scroll(self):
        o = D.run(f'''for (int i = 1; i <= 3; i++) {{ you(); draw(i * 1111); lands(i & 1); {SETTLE} puffs(); }}
    for (int i = 0; i < 3; i++) {{ lv_obj_update_layout(s_chat_list); lv_obj_scroll_to_view(lv_obj_get_parent(lv_obj_get_parent(s_camcards[i].clip)), LV_ANIM_OFF); tick(12); printf("at%d %d %d\\n", i, shows(i), on_glass(i)); }}
    {CLOSE} {OPEN} for (int i = 0; i < 3; i++) {{ lv_obj_scroll_to_view(lv_obj_get_parent(lv_obj_get_parent(s_camcards[i].clip)), LV_ANIM_OFF); tick(12); printf("re%d %d %d\\n", i, shows(i), on_glass(i)); }}''')
        for k in ("at", "re"):
            for i in range(3):
                w = str((i + 1) * 1111)
                self.assertIn(f"{k}{i} {w} {w}\n", o)

    def test_a_replaced_ones_bubble_isnt_lost(self):
        o = D.run('draw(1111); find(1)->drop = true; draw(2222); lands(false); s_say = true; order_log(); lv_obj_delete(lv_obj_get_child(s_chat_list, (int)lv_obj_get_child_count(s_chat_list) - 1)); order_log();')
        self.assertIn("log drawing bubbles: 2, 0 lost\nlog drawing bubbles: none, 1 lost\n", o)


class Source(unittest.TestCase):
    def test_new_rows_are_named_never_guessed(self):   # a waiting drawing is under every new row: the last one isn't the new one
        self.assertNotIn("lv_obj_get_child(s_chat_list, -1)", NAV)


class Harness(unittest.TestCase):
    def test_what_it_flags(self):
        L = lambda *x: "\n".join(f"2026-12-30 19:10:{i:02d} +{t}s drawing bubbles: {s}" for i, (t, s) in enumerate(x))
        self.assertEqual(G.bubbles(L((445, "1, 0 lost"), (516, "1 2, 0 lost"), (600, "2 3, 0 lost"))), [])   # the oldest went as the chat filled
        self.assertEqual(len(G.bubbles(L((445, "1, 0 lost"), (455, "none, 1 lost"), (516, "2, 1 lost")))), 1)   # 30 Dec
        self.assertEqual(len(G.bubbles(L((445, "1 2, 0 lost"), (516, "2 1, 0 lost")))), 1)
        self.assertEqual(len(G.bubbles(L((445, "1 2, 0 lost"), (516, "3 1 2, 0 lost")))), 1)
        self.assertEqual(G.bubbles(L((445, "1 2, 0 lost"), (12, "1, 0 lost"), (90, "1 2, 0 lost"))), [])                       # started again


if __name__ == "__main__":
    unittest.main()
