"""Owner, 17 Dec 4:36 PM (Settings janky; the log showed half-second gaps): Settings counted the card's
recordings every second under the display lock. Now at most every 30 s, and only while nothing moves."""
import unittest
from pathlib import Path

NAV = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "nav.c").read_text()


class NoCardScanWhileScrolling(unittest.TestCase):
    def test(self):
        t = NAV[NAV.index("static void settings_tick(void)"):]
        t = t[:t.index("\n}\n")]
        # 19 Dec screen pass (Settings' first frame 0.5 s): never under the display lock any more
        self.assertNotIn("storage_count_inbox()", t)
        self.assertIn("int card_n = s_card_n;", t)
        poll = NAV[NAV.index("void nav_card_count_poll(int64_t now_ms)"):]
        poll = poll[:poll.index("\n}\n")]
        self.assertIn("s_card_n = storage_count_inbox();", NAV[NAV.index("static void card_count_task(void *arg)"):])   # 23 Dec: in its own task
        self.assertIn("now_ms - at > 30000", poll)
        m = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "main.c").read_text()
        self.assertIn("nav_card_count_poll(now_ms());", m)
        h = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "nav.h").read_text()
        decl = h.index("void nav_card_count_poll(int64_t now_ms);")
        self.assertLess(decl, h.index("#if CONFIG_PUFFS_TEST_HOOKS"))   # every build, not only test builds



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
