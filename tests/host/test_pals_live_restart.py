"""27 Dec (the animated preview in Faces had stopped): pal_live_go was a one-shot timer that gave up for
good when the middle still wasn't ready at 150 ms; the still's arrival now starts it, never under a finger."""
import pathlib, unittest

NAV = (pathlib.Path(__file__).resolve().parents[2] / "firmware/main/nav.c").read_text()


class LivePreviewComesBack(unittest.TestCase):
    def test_a_late_still_starts_it(self):
        refresh = NAV[NAV.index("static void pal_slots_refresh(void)\n{"):][:900]
        self.assertIn("if (s_pal_live_waits && s_slot_real[1] && !s_pal_live_on && !s_pal_live_timer && !finger) pal_live_go(NULL);", refresh)
        self.assertIn("ui_pager_dragging()", refresh)
        self.assertIn("LV_INDEV_STATE_PRESSED", refresh)

    def test_it_says_when_and_why_not(self):
        go = NAV[NAV.index("static void pal_live_go(lv_timer_t *t)\n{"):NAV.index("static void pal_live_arm(void)\n{")]
        self.assertIn('use_log("faces: live preview %s after %d ms"', go)
        self.assertIn('use_log("faces: live preview %s didn\'t start: %s"', go)
        self.assertIn("s_pal_live_waits = !*why;", go)

    def test_each_landing_rearms_and_clears_the_wait(self):
        arm = NAV[NAV.index("static void pal_live_arm(void)\n{"):][:400]
        self.assertIn("s_pal_live_waits = false;", arm)
        self.assertIn("s_pal_live_armed_at = esp_timer_get_time();", arm)


if __name__ == "__main__":
    unittest.main()
