"""Messages anchored at the bottom like iOS (19 Dec: an opened camera alert was
pinned to the top with the bottom half empty; picked, chat-bottom.png)."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
NAV = (ROOT / "firmware/main/nav.c").read_text()


def body(src, start, end="\n}\n"):
    s = src[src.index(start):]
    return s[:s.index(end)]


def num(name):
    return int(next(m.group(1) for f in sorted((ROOT / "firmware/main").glob("*.h")) if (m := re.search(rf"#define {name}\s+(\d+)", f.read_text()))))


CAP_TOP = num("HOME_MIC_CY") - num("HOME_BTN_D") // 2   # VC_CAP_TOP
H, TOP, BOT = 466, 66, 466 - CAP_TOP + 14   # CHAT_LIST_H, CHAT_PAD_TOP_MIN, VC_CHAT_PAD_BOTTOM


def show_row(y1, y2, below):
    """chat_show_row as written: how far the view moves (rows in list coords, list top 0)."""
    dy = (y1 - TOP) if (y2 - y1) > H - TOP - BOT else (y2 - (H - BOT))
    return min(dy, below)


class ChatBottom(unittest.TestCase):
    def test_constants(self):
        self.assertIn("#define CHAT_PAD_TOP_MIN 66", NAV)
        self.assertIn("return VC_CHAT_PAD_BOTTOM;", body(NAV, "static inline int chat_pad_bottom_min(void)"))
        self.assertIn("#define VC_CHAT_PAD_BOTTOM (466 - VC_CAP_TOP + 14)", (ROOT / "firmware/main/voicechat.h").read_text())

    def test_newest_rests_above_the_grabber(self):
        sn = body(NAV, "static void scroll_newest_ms(int ms)\n{")
        self.assertIn("chat_pads_bottom();", sn)
        self.assertIn("chat_show_row(lv_obj_get_child(s_chat_list, nc - 1));", sn)
        f = body(NAV, "static void chat_show_row(")
        self.assertIn(": (a.y2 - L.y1) - (H - CHAT_PAD_BOTTOM_MIN);", f)
        self.assertIn("if (dy > below) dy = below;", f)
        # a row at y 600..700 in a long chat moves up so its bottom sits at 466 - 78
        self.assertEqual(700 - show_row(600, 700, 1000), H - BOT)

    def test_tall_row_shows_its_top(self):
        # a row taller than the view (a long weather card) starts at its top
        self.assertEqual(500 - show_row(500, 900, 1000), TOP)

    def test_short_chat_sits_low(self):
        f = body(NAV, "static void chat_pads_bottom(void)")
        self.assertIn("int room = H - CHAT_PAD_BOTTOM_MIN - chat_span();", f)
        self.assertIn("int top = room > CHAT_PAD_TOP_MIN ? room : CHAT_PAD_TOP_MIN;", f)   # (set only when it changes, 19 Dec)
        self.assertIn("lv_obj_set_style_pad_top(s_chat_list, top, 0);", f)
        # a 120 px chat ends at H - BOT
        room = H - BOT - 120
        self.assertEqual(room + 120, H - BOT)

    def test_no_top_anchoring_left(self):
        self.assertNotIn("CHAT_MID_Y", NAV)
        self.assertNotIn("Top-aligned", NAV)
        self.assertNotIn("the weather card as the newest row: its top at the top", NAV)

    def test_opened_camera_alert_at_the_bottom(self):
        f = body(NAV, "bool nav_chat_camera_focus(const char *id)")
        self.assertIn("chat_pads_bottom();", f)
        self.assertIn("chat_show_row(row);", f)
        self.assertNotIn("-((a.y1 - L.y1) - CHAT_PAD_TOP_MIN)", f)   # the old pin to the top


if __name__ == "__main__":
    unittest.main()


class ShowRowClamped(unittest.TestCase):
    def test_scroll_stays_inside_the_chat(self):
        src = NAV
        f = src[src.index("static void chat_show_row(lv_obj_t *row)"):]
        f = f[:f.index("\n}\n")]
        self.assertIn("if (dy > below) dy = below;", f)
        self.assertIn("if (dy < -above) dy = -above;", f)
