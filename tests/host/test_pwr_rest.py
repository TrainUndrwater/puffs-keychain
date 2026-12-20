"""Owner, 17 Dec 4:11 PM: "power once should turn off the screen and give me the green circle."
One PWR press: dark but for the 48 px green dot, plugged in or not; a press, touch, BOOT or raise wakes it."""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
MAIN = (FW / "main.c").read_text()
AV = (FW / "avatar.c").read_text()


def body(src, sig):
    b = src[src.index(sig):]
    return b[:b.index("\n}\n")]


class PwrRest(unittest.TestCase):
    def test_press_asks_for_the_dot(self):
        c = MAIN[MAIN.index("case EV_BTN_PWR:"):]
        c = c[:c.index("break;")]
        self.assertIn("if (!woke_screen && now_ms() > 6000) {", c)   # a press that woke it only wakes it
        self.assertIn("s_rest_req = now_ms();", c)
        self.assertIn("nav_home();", c)                              # a conversation ends, as a swipe-away
        self.assertNotIn("audio_set_ambient_saved", c)               # no more always-on toggle

    def test_dot_once_quiet_on_any_power(self):
        m = body(MAIN, "static void screen_maybe_sleep(bool busy)")
        self.assertIn("if (s_rest_req && !busy && s_screen != SCREEN_OFF) { screen_rest_now(); return; }", m)
        r = body(MAIN, "static void screen_rest_now(void)")
        self.assertIn("avatar_rest(2);", r)
        self.assertIn("s_screen = SCREEN_OFF;", r)
        self.assertIn("if (REST_ONLY == 1 || !s_on_battery) {", r)   # on the charger the press dozes (19 Dec 9:13 AM)

    def test_wakes_and_cancels(self):
        self.assertIn("avatar_rest(0);", body(MAIN, "static void screen_wake(void)"))
        for case in ("case EV_BTN_NOTE:", "case EV_TOUCH:"):
            self.assertIn("s_rest_req = 0;", MAIN[MAIN.index(case):][:120])

    def test_no_zs_over_the_dot(self):
        s = AV[AV.index("case MOOD_SLEEP:   // dozing"):][:300]
        self.assertIn("if (s_rest_stage == 2) break;", s)


if __name__ == "__main__":
    unittest.main()
