"""Owner, 17 Dec 4:00 PM (on battery): after 60 s idle the screen goes black but for the sleeping
z's; 3 minutes after that only a green dot the size of the orange alerts badge is lit.
Any touch, press, raise or plug wakes it as before; on USB it dozes and goes off as before."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
MAIN = (FW / "main.c").read_text()
AV = (FW / "avatar.c").read_text()
WATCH = (FW / "watch.c").read_text()
KCONF = (FW / "Kconfig.projbuild").read_text()


def body(src, sig):
    b = src[src.index(sig):]
    return b[:b.index("\n}\n")]


class BatteryRest(unittest.TestCase):
    def test_zs_after_60s(self):
        self.assertRegex(KCONF, r"config PUFFS_SCREEN_TIMEOUT_SEC[^\n]*\n[^\n]*\n\s*default 60\n")
        m = body(MAIN, "static void screen_maybe_sleep(bool busy)")
        doze = m[m.index("if (s_screen == SCREEN_AWAKE && idle >"):m.index("} else if (REST_ONLY == 0 && s_on_battery && s_screen == SCREEN_DOZING")]
        self.assertIn("screen_doze();", doze)
        self.assertIn("avatar_rest(1);", body(MAIN, "static void screen_doze(void)   // black"))
        self.assertIn("            return;\n        }\n        screen_doze();", doze)   # the Z's on any power (4:34 PM; 19 Dec 9:13 AM)

    def test_dot_3_minutes_later(self):
        self.assertIn("#define REST_ZZZ_SEC 180", MAIN)
        m = body(MAIN, "static void screen_maybe_sleep(bool busy)")
        dark = m[m.index("} else if (REST_ONLY == 0 && s_on_battery && s_screen == SCREEN_DOZING"):]
        self.assertIn("idle > (CONFIG_PUFFS_SCREEN_TIMEOUT_SEC + REST_ZZZ_SEC) * 1000", dark)
        self.assertIn("avatar_rest(2);", dark)
        self.assertNotIn("backlight_off", dark)                 # no USB screen-off path left; the dot on battery only (19 Dec 9:13 AM)

    def test_dot_is_badge_sized_and_green(self):
        badge = int(re.search(r"#define BADGE_D (\d+)", WATCH).group(1))
        dot = int(re.search(r"#define REST_DOT_D (\d+)", AV).group(1))
        self.assertEqual(dot, badge)
        r = body(AV, "void avatar_rest(int stage)")
        self.assertIn("0x34C759", r)
        self.assertIn("lv_layer_top()", r)                    # over the status strip and the badge
        self.assertIn("lv_obj_move_foreground(s_rest)", r)
        self.assertIn("lv_obj_set_parent(s_sleep_z[i], stage ? s_rest : s_scr)", r)   # the z's ride on the cover
        self.assertIn("if (stage == 2) fx_reset();", r)       # the dot alone: z's stop
        # nothing decoded underneath: the rest stage holds the pal's frames (since the Watch home
        # screen, 18 Dec, one helper decides for the rest cover, a panel and the Watch face)
        self.assertIn("s_rest_stage = stage;\n    big_z(stage == 1);\n    pal_cover_apply();", r)   # the big Z (19 Dec 2:33 PM) in between
        self.assertIn("bool off = s_covered || s_rest_stage || s_face;\n    sprites_hold(128, off);", AV)

    def test_wake_takes_the_cover_off(self):
        w = body(MAIN, "static void screen_wake(void)")
        self.assertIn("avatar_rest(0);", w)
        self.assertNotIn("rest_show", MAIN)                   # the old 8 px dot is gone

    def test_zs_drawn_on_the_cover_even_over_chat(self):
        z = body(AV, "static void fx_z(void *obj, int32_t v)")
        self.assertIn("lv_obj_get_parent(obj) == s_scr && (nav_chat_open()", z)


if __name__ == "__main__":
    unittest.main()
