"""28 Dec 9:26: a swipe down while Puffs was starting opened Alerts before its lock was made: assert, restart.
Touches are off from the screen's start until everything they can reach is made."""
import pathlib, unittest
M = (pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main" / "main.c").read_text()


class NoTouchWhileStarting(unittest.TestCase):
    def test_off_until_everything_is_made(self):
        self.assertEqual(M.count("lv_indev_enable("), 2)
        start, off = M.index("bsp_display_start_with_config(&disp_cfg);"), M.index("lv_indev_enable(NULL, false);")
        on = M.index("lv_indev_enable(NULL, true);")
        self.assertLess(start, off)
        self.assertNotIn("_init(", M[start:off].replace("watch_init had", ""))   # nothing between the screen and it
        for made in ("avatar_init();", "nav_init(lv_screen_active());", "watch_init();", "music_init();", "haptic_start();",
                     "sync_init();", "mac_status_start();", "live_kit_init();", "nest_init();", "wake_start()"):
            self.assertLess(off, M.index(made), made)
            self.assertLess(M.index(made), on, made)

    def test_on_again_on_every_path_into_the_loop(self):
        on = M.index("lv_indev_enable(NULL, true);")
        self.assertLess(M.index("for (;;) {", on) - on, 200)          # right before the main loop
        self.assertNotIn("return;", M[M.index("lv_indev_enable(NULL, false);"):on])


if __name__ == "__main__":
    unittest.main()
