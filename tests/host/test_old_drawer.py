"""The old Apps drawer is back (owner, 18 Dec 8:25 PM: "App switcher is too laggy. Keep the existing
one."): three across, six tiles in two full rows, the Silent pill at 220 x 56, the grabber, the LAB
tag on Haptics; no switcher and no App layout setting."""
import re
import unittest
from pathlib import Path

M = Path(__file__).resolve().parents[2] / "firmware" / "main"


class OldDrawer(unittest.TestCase):
    def setUp(self):
        self.nav = (M / "nav.c").read_text()

    def test_six_tiles_three_across(self):
        tiles = re.findall(r'icon_tile\((TILE_\w+), APPS_COL\((\d)\), APPS_ROW\((\d)\)', self.nav)
        self.assertEqual(tiles, [
            ("TILE_CHAT", "0", "0"), ("TILE_PALS", "1", "0"), ("TILE_MUSIC", "2", "0"),
            ("TILE_HAPTICS", "0", "1"), ("TILE_SETTINGS", "1", "1"), ("TILE_CAMS", "2", "1"),
            ("TILE_GUIDE", "0", "2"),   # Guide QR app starts a third row (owner, 19 Dec 1:52 PM)
            ("TILE_LIVE", "1", "2"),    # Live voice (owner, 21 Dec 2026)
        ])
        self.assertIn("#define APPS_COL(c)  (233 + ((c) - 1) * 124)", self.nav)

    def test_pill_grabber_lab(self):
        self.assertIn("s_incog_pill = box(s_apps_grid, 220, APPS_PILL_H, LV_RADIUS_CIRCLE, 0x2C2C2E);", self.nav)
        self.assertNotIn("grab = box(", self.nav)   # the shared bar (ui_sheet_grabber), never one of its own
        self.assertNotIn('"LAB"', self.nav)   # Haptics is no longer experimental (owner, 19 Dec 7:39 AM)

    def test_no_switcher_no_app_layout(self):
        self.assertNotIn("App layout", self.nav)
        self.assertNotIn("applayout", self.nav)
        self.assertNotIn('#include "switcher.h"', self.nav)
        for f in ("switcher.c", "switcher.h", "switcher_logic.c", "switcher_logic.h", "icon_round.c"):
            self.assertFalse((M / f).exists(), f)
        self.assertNotIn("switcher", (M / "CMakeLists.txt").read_text())


if __name__ == "__main__":
    unittest.main()
