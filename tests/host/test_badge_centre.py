"""The status group at the top of home (iOS redesign 01, owner approved 12 Dec, 10:12 PM;
replaces the 11 Dec 8:12 rule that put the badge alone on the centre line): the Silent hat,
the battery % in SemiBold 20 and the 48 px orange badge are one row, centred on the screen's
middle line, mid line y 64 (y 40..88), so the listening arc shows above it."""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
AVATAR = (ROOT / "firmware/main/avatar.c").read_text()
WATCH = (ROOT / "firmware/main/watch.c").read_text()


def body(src, start, n=1400):
    return src[src.index(start):][:n]


class StatusGroupTest(unittest.TestCase):
    def test_row_is_centred(self):
        place = body(AVATAR, "static void status_place(void)\n{")
        self.assertIn("int left = 233 - (bw + gap + gw) / 2;", place)            # the whole row on the centre line
        self.assertIn("lv_obj_set_pos(s_batt, left, STATUS_MID_Y - bh / 2);", place)
        self.assertIn("lv_obj_set_pos(s_status_badge, left + bw + gap, STATUS_MID_Y - gh / 2);", place)
        self.assertIn("#define STATUS_MID_Y     UI_HOME_ROW_MID", AVATAR)   # 69 since 19 Dec (5 px under the strip)
        self.assertIn("#define STATUS_BADGE_GAP 12", AVATAR)

    def test_sizes(self):
        self.assertIn("s_batt_n = label(s_batt, &inter_semibold_20, STATUS_GREY);", AVATAR)   # 20 px, was 16
        self.assertIn("#define BADGE_D 48", WATCH)                                            # was 54
        self.assertIn("s_badge_n = label(s_badge, &inter_semibold_26, 0xFFFFFF, \"0\");", WATCH)
        self.assertIn("lv_obj_set_ext_click_area(s_badge, 18);", WATCH)                       # still ~84 px to touch

    def test_badge_placed_with_the_battery(self):
        self.assertIn("avatar_badge_beside(s_badge, !lv_obj_has_flag(s_badge, LV_OBJ_FLAG_HIDDEN));", WATCH)
        hit = body(WATCH, "bool watch_badge_hit(int x, int y)", 500)
        self.assertIn("lv_obj_get_coords(s_badge, &a);", hit)                                 # the touch follows it
        # the battery's width changes (9% / 82%): the row is laid out again each time
        self.assertIn("status_place();", body(AVATAR, "void avatar_set_battery(int percent, bool charging)"))
        self.assertIn("status_place();", body(AVATAR, "void avatar_set_incognito(bool on)", 500))


if __name__ == "__main__":
    unittest.main()
