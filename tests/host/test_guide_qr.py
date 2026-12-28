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
    """The 231 x 231 picture as nav.c's guide_qr_image() paints it from guide_qr.c's module bits (lean program,
    27 Dec: the bits replaced the baked picture)."""
    s = (FW / "guide_qr.c").read_text()
    n = int(re.search(r"guide_qr_n = (\d+)", s).group(1))
    m = int(re.search(r"guide_qr_module = (\d+)", s).group(1))
    body = re.search(r"const uint8_t guide_qr_bits\[\d+\] = \{(.*?)\n\};", s, re.S).group(1)
    bits = bytes(int(x, 16) for x in re.findall(r"0x[0-9a-f]+", body))
    rb = (n + 7) // 8
    px = bytearray()
    for y in range(n):
        row = bytearray()
        for x in range(n):
            row += bytes([0 if bits[y * rb + x // 8] & (0x80 >> (x % 8)) else 255]) * m
        px += row * m
    return bytes(px)


class GuideQr(unittest.TestCase):
    def test_drawer_tile(self):
        nav = (FW / "nav.c").read_text()
        self.assertIn('icon_tile(TILE_GUIDE, APPS_COL(2), APPS_ROW(1) + APPS_GRID_Y, &icon_guide, "Guide");', nav)   # second row, right (21 Dec 12:53 PM)
        self.assertIn("case TILE_GUIDE: guide_open_panel(); break;", nav)
        cm = (FW / "CMakeLists.txt").read_text()
        self.assertIn('"icons_z.c"', cm)   # its icon deflated there (27 Dec)
        self.assertIn("IZ_GUIDE", (FW / "icons_z.h").read_text())
        self.assertIn('"guide_qr.c"', cm)

    def test_page_draws_the_baked_picture(self):   # no QR maths on the keychain
        nav = (FW / "nav.c").read_text()
        body = nav[nav.index("static void guide_open_panel(void)   // display lock held"):]
        body = body[:body.index("\n}\n")]
        self.assertIn("lv_image_set_src(q, qr);", body)
        self.assertIn("guide_qr_image()", body)
        self.assertIn("if (!s_guide)", body)   # made once
        self.assertNotIn("notes_drag_cb", body)   # closes by the shared pull (pull_down_tick), as every app
        self.assertNotIn("lv_qrcode", nav)

    def test_qr_picture(self):
        s = (FW / "guide_qr.c").read_text()
        self.assertIn(f'guide_qr_url[] = "{URL}"', s)
        self.assertIn("guide_qr_n = 33, guide_qr_module = 7", s)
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

    def test_same_picture_as_the_baked_one(self):
        # lean program (27 Dec): what the keychain paints is byte for byte the 53 KB picture guide_qr.c held before
        import hashlib
        self.assertEqual(hashlib.sha256(qr_pixels()).hexdigest(),
                         "53487e4304d294198c891d1500b089ad79d3a5c26d07c1dc04f9187922382520")

    def test_painted_at_open_with_a_text_fallback(self):
        nav = (FW / "nav.c").read_text()
        f = nav[nav.index("static const lv_image_dsc_t *guide_qr_image(void)"):]
        f = f[:f.index("\n}\n")]
        self.assertIn("heap_caps_malloc((size_t)side * side, MALLOC_CAP_SPIRAM)", f)
        self.assertIn("if (s_guide_qr.data) return &s_guide_qr;", f)   # painted once
        self.assertIn("? 0 : 255, m)", f)
        body = nav[nav.index("static void guide_open_panel(void)   // display lock held"):]
        body = body[:body.index("\n}\n")]
        self.assertIn('if (!qr) {   // the fallback: the address, plainly', body)
        self.assertIn('guide_qr_url + strlen("https://")', body)
        self.assertNotIn("guide_qr_px", (FW / "guide_qr.c").read_text())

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
