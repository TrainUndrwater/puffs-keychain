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
        self.assertIn("rest_dot();", dark)
        self.assertIn("avatar_rest(dark ? 3 : 2);", body(MAIN, "static void rest_dot(void)"))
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
        self.assertIn("if (stage >= 2) { fx_reset(); zzz_on(false);", r)       # the dot alone: z's stop (their pixels go, 27 Dec)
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


class PanelOffOvernight(unittest.TestCase):
    """Owner, 21 Dec 7:24 and 7:25 AM: no dot from 10:30 PM to 7 AM on battery, the panel powered down. By day and on USB as before."""
    def test_only_quiet_hours_on_battery(self):
        import subprocess, tempfile
        src = MAIN[MAIN.index("#define DARK_FROM_MIN"):MAIN.index("static bool rest_dark(void)")]
        with tempfile.TemporaryDirectory() as d:
            c = Path(d) / "t.c"
            c.write_text("#include <stdbool.h>\n#include <stdio.h>\n" + src + """int main(void) {
    int t[][4] = {{1,1,22,29},{1,1,22,30},{1,1,23,59},{1,1,0,0},{1,1,6,59},{1,1,7,0},{1,1,12,0},{1,1,21,30},{0,1,23,0},{1,0,23,0}};
    for (int i = 0; i < 10; i++) putchar('0' + rest_dark_at(t[i][0], t[i][1], t[i][2], t[i][3]));
}""")
            subprocess.run(["cc", "-o", str(Path(d) / "t"), str(c)], check=True)
            out = subprocess.run([str(Path(d) / "t")], capture_output=True, text=True).stdout
        self.assertEqual(out, "0111100000")   # 10:30 PM to 6:59 AM; not at 9:30, on USB, or with no clock
        self.assertIn("return rest_dark_at(s_on_battery, t > 1700000000, lt.tm_hour, lt.tm_min);", MAIN)
        d = body(MAIN, "static void rest_dot(void)")
        self.assertIn("s_panel_pct = dark ? 0 : REST_DOT_BRIGHTNESS;", d)     # by day the dot, as it was
        self.assertIn("if (!dark) panel_power_on();", d)                      # 7 AM: the dot is back
        a = body(AV, "void avatar_rest(int stage)")
        self.assertIn("if (stage == 2) lv_obj_remove_flag(s_rest_dot, LV_OBJ_FLAG_HIDDEN);", a)   # stage 3 has none

    def test_powered_down_on_black(self):
        t = body(MAIN, "static void rest_night_tick(void)")
        self.assertIn("if (s_screen != SCREEN_OFF) return;", t)
        self.assertIn("!s_panel_off && now_ms() - s_black_at > REST_BLACK_MS", t)   # the black frame first
        self.assertLess(t.index('screen_lock("panel off")'), t.index("board_display_sleep();"))
        self.assertIn('"panel off, %d mV"', t)
        self.assertIn("!(avatar_rest_stage() == 3 && !s_panel_off) &&", MAIN)       # no nap before it's off

    def test_every_way_back_lights_it_first(self):
        on = body(MAIN, "static void panel_power_on(void)")
        self.assertIn("board_display_unsleep();", on)
        self.assertIn('"panel on, %d mV"', on)
        w = body(MAIN, "static void screen_wake(void)")
        self.assertLess(w.index("panel_power_on();"), w.index("avatar_rest(0);"))
        self.assertIn("lv_obj_invalidate(lv_screen_active());", w)            # all of it drawn again
        z = body(MAIN, "static void screen_doze(void)   // black")
        self.assertLess(z.index("panel_power_on();"), z.index("avatar_rest(1);"))   # plugged in overnight: the Z's
        b = body((FW / "board.c").read_text(), "void board_display_unsleep(void)")
        self.assertLess(b.index("0x11u"), b.index("pdMS_TO_TICKS(120)"))
        self.assertLess(b.index("pdMS_TO_TICKS(120)"), b.index("0x29u"))

    def test_what_wakes_it_is_untouched(self):
        s = (FW / "pwrsleep.c").read_text()
        self.assertIn("{ PIN_BOOT, PIN_TOUCH, PIN_IMU }", s)
        t = body(MAIN, "static void rest_night_tick(void)") + body(MAIN, "static void rest_dot(void)")
        for no in ("motion_prepare_sleep", "sync_enable", "touch"):
            self.assertNotIn(no, t)


if __name__ == "__main__":
    unittest.main()
