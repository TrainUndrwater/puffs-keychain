"""No Watching app (owner, 18 Dec 8:14 PM: "Get rid of the watching app"). It's gone from the Apps
drawer, its Settings link and its badge rider; the alert stack stays, opened from the home badge,
and so do camera alerts."""
import unittest
from pathlib import Path

M = Path(__file__).resolve().parents[2] / "firmware" / "main"


class NoWatchingApp(unittest.TestCase):
    def test_drawer_has_no_watching(self):
        nav = (M / "nav.c").read_text()
        self.assertNotIn('"Watching")', nav)
        self.assertNotIn("icon_tile(TILE_WATCH", nav)
        self.assertNotIn("watch_attach_tile_badge(", nav)

    def test_settings_drop_it(self):
        nav = (M / "nav.c").read_text()
        self.assertNotIn('m_link(pg, LV_SYMBOL_EYE_OPEN, "Watching", -1);', nav)

    def test_alert_stack_still_opens(self):
        w = (M / "watch.c").read_text()
        self.assertIn("static void open_alert_stack(void) { close_all(); list_open(3); }", w)
        self.assertIn("static void badge_cb(lv_event_t *e) { (void)e; if (!nav_last_was_drag()) open_alert_stack(); }", w)
        self.assertIn("void watch_open_alert_id(const char *id) { open_alert(id); }", w)


if __name__ == "__main__":
    unittest.main()
