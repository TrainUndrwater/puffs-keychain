"""An update's restart in the quiet hours stays dark (26 Dec: updates go on overnight on the charger as
soon as they're ready); the first touch or raise lights it as from the dot (screen_wake)."""
import pathlib
import unittest

MAIN = (pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main" / "main.c").read_text()


class DarkUpdateBoot(unittest.TestCase):
    def setUp(self):
        i = MAIN.index("lv_refr_now(NULL);   // black (or the first fox frame) is now in the panel")
        self.up = MAIN[i:MAIN.index('mem_note("after boot");', i)]

    def test_only_a_software_restart_in_the_quiet_hours(self):
        self.assertIn("bool dark_boot = esp_reset_reason() == ESP_RST_SW && (rested || (time(NULL) > 1700000000 && cam_quiet_now()));",
                      self.up)

    def test_and_where_it_rested_as_the_update_came(self):   # 30 Dec
        self.assertIn("bool rested = s_rest_boot == REST_BOOT;", self.up)
        self.assertLess(self.up.index("s_rest_boot == REST_BOOT"), self.up.index("s_rest_boot = 0;"))
        self.assertIn("s_rest_boot = s_screen != SCREEN_AWAKE ? REST_BOOT : 0;\n                    esp_restart();", MAIN)

    def test_left_dark_as_at_the_dot_and_lit_otherwise(self):
        self.assertIn("if (dark_boot) s_screen = SCREEN_OFF;", self.up)
        self.assertLess(self.up.index("if (dark_boot) s_screen = SCREEN_OFF;"), self.up.index("bsp_display_backlight_on();"))
        self.assertIn("else {\n        bsp_display_backlight_on();", self.up)
        self.assertIn('batlog(rested ? "screen: an update\'s restart, left dark: it was resting" : "screen: an update\'s restart, left dark: quiet hours");', self.up)   # 31 Dec: by day it said quiet hours

    def test_the_clock_is_local_before_the_quiet_hours_are_asked(self):
        self.assertLess(MAIN.index("    wallclock_init();"), MAIN.index("bool dark_boot ="))

    def test_a_touch_lights_it_from_off(self):
        w = MAIN[MAIN.index("static void screen_wake(void)"):]
        w = w[:w.index("\n}\n")]
        self.assertIn("panel_power_on();", w)
        self.assertIn("ramp_start(s_screen == SCREEN_OFF);", w)

    def test_every_way_of_waking_still_lights_it(self):
        # (coordinator, 26 Dec) a touch, the raise or a tap of the case, both buttons, a camera alert
        touch = MAIN[MAIN.index("if (lv_display_get_inactive_time(NULL) < 400) {"):][:200]
        self.assertIn("screen_wake();", touch)
        ev = MAIN[MAIN.index("// things you do wake the screen; background events"):]
        ev = ev[:ev.index("switch (ev.type) {", ev.index("switch (ev.type) {") + 1)]
        self.assertIn("default:\n                woke_screen = s_screen != SCREEN_AWAKE;\n                screen_wake();", ev)
        for quiet in ("EV_SYNC_ACTIVE", "EV_MAC_WORKING"):   # the background ones are named; buttons and the raise aren't
            self.assertIn(quiet, ev)
        for wakes in ("EV_BTN_NOTE", "EV_BTN_PWR", "EV_RAISE", "EV_TAP"):
            self.assertNotIn(wakes, ev)
        cam = MAIN[MAIN.index("case EV_CAMERA_WAKE:"):][:400]
        self.assertIn("screen_wake();", cam)
        pwr = MAIN[MAIN.index("case EV_BTN_PWR:"):][:900]
        self.assertIn("if (!woke_screen && now_ms() > 6000) {", pwr)   # a PWR press that woke it only wakes it

    def test_a_crash_restart_lights_as_before(self):
        # panics and watchdogs aren't ESP_RST_SW: only an update's (or a restart asked for) stays dark
        cond = self.up[self.up.index("bool dark_boot"):self.up.index(";", self.up.index("bool dark_boot"))]
        for crash in ("ESP_RST_PANIC", "ESP_RST_INT_WDT", "ESP_RST_TASK_WDT", "ESP_RST_WDT", "ESP_RST_BROWNOUT"):
            self.assertNotIn(crash, cond)
        self.assertIn("== ESP_RST_SW", cond)


if __name__ == "__main__":
    unittest.main()
