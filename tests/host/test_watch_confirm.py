"""iOS redesign 09 (owner approved 12 Dec, 10:12 PM): a watch's Cancel / Watch it in the chat use
the shared button: 150 x 60 px pills (170 alone), fully rounded, white SemiBold 22, red no and
green yes, centred under the bubbles. The alert-to-chat flow's three answers (No / Yes / Ask)
keep their look (owner: leave that flow alone)."""
import unittest
from pathlib import Path

NAV = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "nav.c").read_text()


class WatchConfirm(unittest.TestCase):
    def test_shared_pill(self):
        p = NAV[NAV.index("static void chat_pill(lv_obj_t *row"):][:600]
        self.assertIn("box(row, LV_SIZE_CONTENT, PILL_H, PILL_H / 2, color);", p)
        self.assertIn("lv_obj_set_style_min_width(b, PILL_W, 0);", p)
        self.assertIn("label(b, &inter_semibold_22, 0xFFFFFF, word);", p)
        for d in ("#define PILL_H     60", "#define PILL_W     150", "#define PILL_W_ONE 170"):
            self.assertIn(d, NAV)

    def test_two_answers_centred(self):
        a = NAV[NAV.index("bool nav_chat_alert3("):][:3200]
        self.assertIn("lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);", a)
        self.assertIn('chat_pill(row, id, no, 0xFF453A);', a)
        self.assertIn('chat_pill(row, id, yes, 0x30D158);', a)

    def test_alert_answers_unchanged(self):
        a = NAV[NAV.index("bool nav_chat_alert3("):][:3200]
        self.assertIn("lv_obj_set_height(lv_obj_get_child(row, k), 56);", a)
        self.assertIn("lv_obj_set_style_min_width(lv_obj_get_child(row, k), 90, 0);", a)
        self.assertIn("chat_pill(row, id, ask, 0x3A3A3C);", a)


if __name__ == "__main__":
    unittest.main()
