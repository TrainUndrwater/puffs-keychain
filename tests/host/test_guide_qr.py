"""Guide app (owner, 19 Dec 1:19 PM: "New app in drawer, a QR code people can scan to navigate to
guide.html"; mockup firmware/mockups/guide-qr OK'd 1:52 PM, orange icon). Presence checks, plus the
baked QR picture really holds the guide URL."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
URL = "https://trainundrwater.github.io/puffs-keychain/guide.html"


def qr_pixels():
    s = (FW / "guide_qr.c").read_text()
    body = re.search(r"static const uint8_t guide_qr_px\[\] = \{(.*?)\n\};", s, re.S).group(1)
    return bytes(int(x) for x in re.findall(r"\d+", body))


class GuideQr(unittest.TestCase):
    def test_drawer_tile(self):
        nav = (FW / "nav.c").read_text()
        self.assertIn('icon_tile(TILE_GUIDE, APPS_COL(2), APPS_ROW(1) + APPS_GRID_Y, &icon_guide, "Guide");', nav)   # second row, right (21 Dec 12:53 PM)
        self.assertIn("case TILE_GUIDE: guide_open_panel(); break;", nav)
        cm = (FW / "CMakeLists.txt").read_text()
        self.assertIn('"icon_guide.c"', cm)
        self.assertIn('"guide_qr.c"', cm)

    def test_page_draws_the_baked_picture(self):   # no QR maths on the keychain
        nav = (FW / "nav.c").read_text()
        body = nav[nav.index("static void guide_open_panel(void)   // display lock held"):]
        body = body[:body.index("\n}\n")]
        self.assertIn("lv_image_set_src(q, &guide_qr);", body)
        self.assertIn("if (!s_guide)", body)   # made once
        self.assertNotIn("notes_drag_cb", body)   # closes by the shared pull (pull_down_tick), as every app
        self.assertNotIn("lv_qrcode", nav)

    def test_qr_picture(self):
        s = (FW / "guide_qr.c").read_text()
        self.assertIn(f'guide_qr_url[] = "{URL}"', s)
        self.assertIn(".cf = LV_COLOR_FORMAT_L8, .w = 231, .h = 231", s)
        px = qr_pixels()
        self.assertEqual(len(px), 231 * 231)
        self.assertTrue(set(px) <= {0, 255})
        # 7 px modules: the three finder patterns' corners are dark, their rings light
        for x, y in ((0, 0), (230, 0), (0, 230)):
            self.assertEqual(px[y * 231 + x], 0, (x, y))
        self.assertEqual(px[10 * 231 + 10], 255)

    def test_qr_matches_url(self):   # the picture is the code for the guide URL (needs qrcode to check)
        try:
            import sys
            sys.path.insert(0, str(ROOT / "tools"))
            import make_guide_qr
            m = make_guide_qr.matrix(URL)
        except ImportError:
            self.skipTest("qrcode not installed")
        px = qr_pixels()
        for y, row in enumerate(m):
            for x, dark in enumerate(row):
                self.assertEqual(px[(y * 7 + 3) * 231 + x * 7 + 3], 0 if dark else 255, (x, y))

    def test_icon(self):
        s = (FW / "icon_guide.c").read_text()
        body = re.search(r"static const uint8_t icon_guide_px\[\] = \{(.*?)\n\};", s, re.S).group(1)
        b = bytes(int(x) for x in re.findall(r"\d+", body))
        S = 100   # the drawer's size: last night's again (owner, 21 Dec 2:14 PM)
        self.assertEqual(len(b), S * S * 3)
        a = b[S * S * 2:]
        self.assertEqual(a[12 * S + 12], 0)    # round, like the others
        self.assertEqual(a[50 * S + 50], 255)
        px = b[2 * (50 * S + 8)] | (b[2 * (50 * S + 8) + 1] << 8)
        r, g, bl = (px >> 11) << 3, ((px >> 5) & 63) << 2, (px & 31) << 3
        self.assertGreater(r, bl + 100, (r, g, bl))   # orange
        self.assertTrue((ROOT / "tools" / "drawer-icons" / "guide.png").exists())


if __name__ == "__main__":
    unittest.main()
