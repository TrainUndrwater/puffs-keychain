import os
"""Directions QR on the place card's full-screen map (owner, 22 Dec 3:42 PM): a 52 px #0A84FF button in the name pill
opens a QR code of https://maps.apple.com/?daddr=<the place's address>, destination only (never home, never a start
point); made at tap time in PSRAM with a 2-module quiet zone and whole-pixel modules, about 259 px; the longest address
still scans (the Mac's own reader, Vision); no address, no button; a tap or a swipe up goes back to the map."""
import ctypes
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
LV = ROOT / "firmware" / "managed_components" / "lvgl__lvgl"
LONGEST = ("#4000 Example Boulevard Northeast, Suite #1200 & Annex, Sampletown/Upper, WA 98000, United Sta")[:95]

MAIN = r"""#include <stdio.h>
#include <stdlib.h>
#include "place_qr.h"
#include "place_logic.h"
int main(int c, char **v) {
    char url[PLACE_DIR_URL_MAX];
    size_t n = place_dir_url(url, sizeof url, v[1]);
    int side = 0, scale = 0;
    uint8_t *px = n ? place_qr_l8(url, PLACE_QR_PX, &side, malloc, free) : NULL;
    printf("%zu %d\n%s\n", n, side, url);
    if (px) { FILE *f = fopen(v[2], "wb"); fprintf(f, "P5 %d %d 255\n", side, side); fwrite(px, 1, (size_t)side * side, f); fclose(f); }
    return 0;
}
"""


@unittest.skipUnless(LV.is_dir() or os.environ.get("PUFFS_NEED_LVGL"), "LVGL source not fetched in this checkout (the build checkout has it)")
class Code(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = pathlib.Path(tempfile.mkdtemp())
        (cls.d / "t.c").write_text(MAIN)
        subprocess.run(["cc", "-O1", "-w", "-DLV_USE_QRCODE=1", "-DLV_CONF_SKIP", f"-I{LV / 'src'}", f"-I{LV}", f"-I{FW}",
                        str(cls.d / "t.c"), str(FW / "place_qr.c"), str(FW / "place_logic.c"),
                        str(LV / "src" / "libs" / "qrcode" / "qrcodegen.c"), "-o", str(cls.d / "t")], check=True)

    def make(self, addr):
        pgm = self.d / "q.pgm"
        pgm.unlink(missing_ok=True)
        out = subprocess.run([str(self.d / "t"), addr, str(pgm)], capture_output=True, text=True, check=True).stdout.split("\n")
        n, side = map(int, out[0].split())
        return n, side, out[1], pgm

    def test_destination_only(self):
        n, side, url, _ = self.make("400 Broad St, Seattle, WA")
        self.assertEqual(url, "https://maps.apple.com/?daddr=400%20Broad%20St%2C%20Seattle%2C%20WA")
        for word in ("saddr", "sll", "home", "&"):
            self.assertNotIn(word, url)

    def test_no_address_no_code(self):
        self.assertEqual(self.make("   ")[:2], (0, 0))

    def test_size_quiet_zone_whole_pixels(self):
        n, side, url, pgm = self.make(LONGEST)
        self.assertTrue(200 <= side <= 259, side)
        data = pgm.read_bytes()
        px = data[data.index(b"255\n") + 4:]
        rows = [px[i * side:(i + 1) * side] for i in range(side)]
        dark = [y for y in range(side) if 0 in rows[y]]
        top = dark[0]                                     # the quiet zone: 2 modules of white
        first = rows[top].index(0)
        run = next(i for i in range(first, side) if rows[top][i] != 0) - first   # the finder: 7 modules
        self.assertEqual(run % 7, 0)
        module = run // 7
        self.assertGreaterEqual(module, 2)
        self.assertEqual(top, 2 * module)
        self.assertEqual(side % module, 0)

    @unittest.skipUnless(shutil.which("swiftc"), "no Swift on this Mac")
    def test_longest_address_scans(self):
        scan = self.d / "scan"
        if not scan.exists():
            subprocess.run(["swiftc", "-O", str(ROOT / "tests" / "host" / "tools" / "qr_scan.swift"), "-o", str(scan)],
                           check=True, capture_output=True)
        for addr in (LONGEST, "%" * 95, "Space Needle, 400 Broad St, Seattle, WA 98109"):
            n, side, url, pgm = self.make(addr)
            got = subprocess.run([str(scan), str(pgm)], capture_output=True, text=True, check=True).stdout.strip()
            self.assertEqual(got, url, addr[:20])


class Wired(unittest.TestCase):
    def test_presence(self):
        ca, pc = (FW / "cam_alert.c").read_text(), (FW / "place_card.c").read_text()
        self.assertIn("lv_color_hex(0x0A84FF)", ca)
        self.assertIn("lv_obj_set_size(b, 52, 52)", ca)
        self.assertIn('"Directions"', ca)
        self.assertIn('"Scan with your phone"', ca)
        self.assertIn("place_qr_l8(url, PLACE_QR_PX", ca)
        self.assertIn("if (s_dest[0]) dir_button(s_words);", ca)            # no address: no button
        self.assertIn("s_still_words ? s_dest_next", ca)                    # only a place's map
        self.assertIn("&& !s_qr_page; }", ca)                               # its swipe up is the page's, not the player's
        self.assertIn("LV_DIR_TOP", ca[ca.index("static void qr_page_back"):])
        self.assertIn("cam_alert_place_dest(addr);", pc)
        self.assertIn('"place_qr.c"', (FW / "CMakeLists.txt").read_text())
        self.assertIn("CONFIG_LV_USE_QRCODE=y", (ROOT / "firmware" / "sdkconfig.defaults").read_text())

    def test_never_home(self):
        for f in ("cam_alert.c", "place_qr.c", "place_logic.c"):
            src = (FW / f).read_text()
            self.assertNotIn("home_coords", src)
            self.assertNotIn("saddr", src)


if __name__ == "__main__":
    unittest.main()
