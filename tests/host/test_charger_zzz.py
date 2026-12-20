"""On the charger, resting is only ever the Z's (owner, 19 Dec 9:12-9:13 AM: "Just have the ZZZ
mode"): no green dot, no deep sleep, Wi-Fi on. Plugging in at the dot goes back to the Z's;
unplugging in the Z's stays there and the battery timers start from then. Battery unchanged."""
import unittest
from pathlib import Path

MAIN = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "main.c").read_text()
LOGIC = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "cam_alert_logic.c").read_text()


def body(head):
    b = MAIN[MAIN.index(head):]
    return b[:b.index("\n}\n")]


class ChargerRestsInZzz(unittest.TestCase):
    def test_no_dot_on_the_charger(self):
        sleep = body("static void screen_maybe_sleep(bool busy)")
        self.assertIn("REST_ONLY == 0 && s_on_battery && s_screen == SCREEN_DOZING", sleep)
        self.assertIn("if ((REST_ONLY == 2 || cam_dot) && s_on_battery) {", sleep)
        rest = body("static void screen_rest_now(void)")
        self.assertIn("if (REST_ONLY == 1 || !s_on_battery) {", rest)   # PWR on the charger: the Z's

    def test_no_deep_sleep_or_wifi_off_on_the_charger(self):
        self.assertIn("if (on_battery && MILESTONE >= 1 && talk == TALK_IDLE &&", MAIN)
        self.assertIn("if (!on_battery || stage == CAM_STAGE_AWAKE) return CAM_WIFI_ON;", LOGIC)

    def test_plug_and_unplug_edges(self):
        self.assertIn("if (!on_battery && s_screen == SCREEN_OFF) screen_doze();", MAIN)
        self.assertIn("else if (on_battery && s_screen == SCREEN_DOZING)\n"
                      "                    s_last_activity = now_ms() - (int64_t)CONFIG_PUFFS_SCREEN_TIMEOUT_SEC * 1000;", MAIN)


if __name__ == "__main__":
    unittest.main()
