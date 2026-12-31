"""The status group at the top of home: the Silent hat and the battery % in SemiBold 20, one row on the screen's middle line,
under the status strip. The alert count's own badge was hidden since 19 Dec and is gone (30 Dec): the Alerts icon has it."""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
AVATAR = (ROOT / "firmware/main/avatar.c").read_text()
WATCH = (ROOT / "firmware/main/watch.c").read_text()


def body(src, start):
    i = src.index(start)
    return src[i:src.index("\n}\n", i)]


class StatusGroupTest(unittest.TestCase):
    def test_row_is_centred(self):
        place = body(AVATAR, "static void status_place(void)\n{")
        self.assertIn("lv_obj_set_pos(s_batt, 233 - bw / 2, STATUS_MID_Y - lv_obj_get_height(s_batt) / 2);", place)
        self.assertIn("#define STATUS_MID_Y     UI_HOME_ROW_MID", AVATAR)   # 69 since 19 Dec (5 px under the strip)
        self.assertIn("s_batt_n = label(s_batt, &inter_semibold_20, STATUS_GREY);", AVATAR)
        # the battery's width changes (9% / 82%): the row is laid out again each time
        self.assertIn("status_place();", body(AVATAR, "void avatar_set_battery(int percent, bool charging)"))
        self.assertIn("status_place();", body(AVATAR, "void avatar_set_incognito(bool on)"))

    def test_the_count_is_on_the_alerts_icon_only(self):
        self.assertNotRegex(WATCH, r"\bs_badge(_n)?\b")
        self.assertIn('lv_label_set_text_fmt(s_tile_badge_n, "%d", n > 99 ? 99 : n);', WATCH)
        self.assertIn("hide(s_tile_badge, n == 0);", WATCH)


if __name__ == "__main__":
    unittest.main()
