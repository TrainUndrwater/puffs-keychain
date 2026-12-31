"""Light mode is gone (30 Dec): Puffs is dark, always. No switch, no second set
of colours, no saved choice read back; a choice left from before is cleared at boot and changes nothing."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware/main"
SRC = {p.name: p.read_text() for p in sorted([*FW.glob("*.c"), *FW.glob("*.h")])}


class NoLightMode(unittest.TestCase):
    def test_no_light_colours_or_switch(self):
        bad = re.compile(r"\btheme_(apply|apply_all|toggle|text|obj)\b|\bnav_(theme|light)\b|\b\w+_set_light\b|\bboard_margin_light\b"
                         r"|\b(TILE|A)_THEME\b|\bs_set_dark\b|\"(Dark|Light) mode\"|[Ll]ight (mode|theme)(?!'s)|either theme|\bif \(!?s_light\) (?:ui|theme|lv)")
        for name, t in SRC.items():
            self.assertEqual([t[:m.start()].count("\n") + 1 for m in bad.finditer(t)], [], name)
        self.assertNotRegex(SRC["nav.c"], r"\bs_light\b")
        self.assertNotIn("VIDEO_LIGHT", (FW / "Kconfig.projbuild").read_text())

    def test_an_old_choice_is_cleared_never_read(self):
        nav = SRC["nav.c"]
        self.assertIn('nvs_erase_key(nh, "light")', nav)
        for name, t in SRC.items():
            self.assertNotRegex(t, r'nvs_(get|set)_\w+\(\w+, "light"', name)

    def test_the_saved_drawer_order_still_means_the_same_icons(self):
        # the order is kept as tile numbers: taking the old Light / Dark tile (4) out must not move the others
        body = re.search(r"^enum \{ (TILE_CHAT.*?) \};", SRC["nav.c"], re.M)[1]
        ids, k = {}, 0
        for w in body.split(","):
            name, _, at = (x.strip() for x in w.partition("="))
            k = int(at) if at else k
            ids[name] = k
            k += 1
        self.assertEqual(ids, {"TILE_CHAT": 0, "TILE_PALS": 1, "TILE_SETTINGS": 2, "TILE_CAMERA": 3, "TILE_REC": 5, "TILE_WATCH": 6,
                               "TILE_MUSIC": 7, "TILE_CAMS": 8, "TILE_GUIDE": 9, "TILE_GALLERY": 10, "TILE_NOTES": 11,
                               "TILE_FORCE": 12, "TILE_ALERTS": 13, "TILES_N": 14})


if __name__ == "__main__":
    unittest.main()
