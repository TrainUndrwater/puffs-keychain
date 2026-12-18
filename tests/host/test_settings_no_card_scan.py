"""Owner, 17 Dec 4:36 PM (Settings janky; the log showed half-second gaps): Settings counted the card's
recordings every second under the display lock. Now at most every 30 s, and only while nothing moves."""
import unittest
from pathlib import Path

NAV = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "nav.c").read_text()


class NoCardScanWhileScrolling(unittest.TestCase):
    def test(self):
        t = NAV[NAV.index("static void settings_tick(void)"):]
        t = t[:t.index("\n}\n")]
        self.assertEqual(t.count("storage_count_inbox()"), 1)
        self.assertIn("else if (still && (card_n < 0 || now - card_at > 30000)) {", t)
        self.assertIn("!lv_anim_get(s_set_scroll, NULL)", t)
        self.assertIn("LV_INDEV_STATE_PRESSED", t)



class OnlyChangedLabels(unittest.TestCase):
    """The once-a-second refresh redrew every value label (a frame mid-scroll each second); only changes now."""
    def test(self):
        for sig in ("static void settings_tick(void)", "static void battery_page_show(const power_detail_t *d)"):
            t = NAV[NAV.index(sig):]
            t = t[:t.index("\n}\n")]
            self.assertNotIn("lv_label_set_text", t, sig)
        self.assertIn("static void set_fmt_if_changed(lv_obj_t *l, const char *fmt, ...)", NAV)


if __name__ == "__main__":
    unittest.main()
