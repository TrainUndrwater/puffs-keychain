"""Drawer names, Incognito, Settings rows and Watching in Inter Regular 28, one
size above the chat's 26 (owner, 11 Dec 8:00, on the card); the chat and the
weather card stay as they are. Widths are measured from the font's own glyph
table, so nothing clips at the new size."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MAIN = ROOT / "firmware/main"


def font(name):
    src = (MAIN / f"{name}.c").read_text()
    adv = [int(a) for a in re.findall(r"\.adv_w = (\d+)", src)]
    # glyph ids: 0 reserved, then 0x20..0x7E in order (the first range)
    return {chr(0x20 + i): adv[i + 1] / 16 for i in range(0x7F - 0x20)}


def width(f, text):
    return sum(f[c] for c in text)


class Font28Test(unittest.TestCase):
    def setUp(self):
        self.f = font("inter_regular_28")
        self.nav = (MAIN / "nav.c").read_text()

    def test_drawer_names(self):
        tile = self.nav[self.nav.index("static lv_obj_t *icon_tile("):]
        tile = tile[:tile.index("return t;")]
        self.assertIn("label(u, APP_LABEL_FONT,", tile)   # in its unit (22 Dec 8:28 PM)   # not SemiBold 16 any more
        self.assertIn("#define APP_LABEL_FONT (&inter_regular_28)", self.nav)
        tiles = re.findall(r'icon_tile\(TILE_\w+, APPS_COL\((\d)\), APPS_ROW\((\d)\)[^"]+"([^"]+)"\)', self.nav)
        self.assertIn("Settings", [t[2] for t in tiles])   # (Watching, the longest, went 18 Dec 8:14 PM)
        f26 = font("inter_regular_26")   # Characters alone: Regular 26, 1 px tighter (20 Dec)
        self.assertIn("lv_obj_set_style_text_font(l, &inter_regular_26, 0);", tile)
        self.assertIn("lv_obj_set_style_text_letter_space(l, -1, 0);", tile)
        w = lambda s: width(f26, s) - (len(s) - 1) if s == "Characters" else width(self.f, s)
        rows = {}
        for c, r, n in tiles:
            rows.setdefault(r, []).append((int(c), n))
        for r, row in rows.items():   # columns 124 px apart: neighbours' names keep an 8 px gap
            row.sort()
            for (c1, a), (c2, b) in zip(row, row[1:]):
                self.assertLessEqual(w(a) / 2 + w(b) / 2 + 8, 124 * (c2 - c1), (a, b))

    def test_incognito_pill(self):
        self.assertIn('label(s_incog_pill, &inter_regular_28, 0x8E8E93, "Silent")', self.nav)
        self.assertLessEqual(40 + 8 + width(self.f, "Silent") + 2 * 16, 220)   # icon, gap, text, ends

    def test_settings_rows(self):
        self.assertIn("label(r, &inter_regular_28, M_LABEL, name)", self.nav)
        names = re.findall(r'm_row\(\w+, [^,]+, "([^"]+)"', self.nav)
        self.assertGreater(len(names), 8)
        for n in names:   # from the icon's edge to a switch (56) on the right, 20 px each side
            self.assertLess(20 + 46 + width(self.f, n) + 12 + 56 + 20, 466, n)

    def test_watching_rows_fit_their_height(self):
        lh28 = 36
        self.assertIn(f".line_height = {lh28},", (MAIN / "inter_regular_28.c").read_text())
        self.assertLess(lh28 + 20 + 10, 72)   # title, a 16 px line under it, padding, in a 72 px row
        watch = (MAIN / "watch.c").read_text()
        self.assertNotIn("inter_regular_26", watch)

    def test_chat_and_weather_unchanged(self):
        self.assertIn("#define CHAT_FONT_BASE  inter_regular_26", self.nav)
        self.assertNotIn("inter_regular_28", (MAIN / "weather_card.c").read_text())
        self.assertIn('s_sb_pct = label(s_sb, &inter_regular_26', self.nav)   # battery %: as is (item 4)


if __name__ == "__main__":
    unittest.main()
