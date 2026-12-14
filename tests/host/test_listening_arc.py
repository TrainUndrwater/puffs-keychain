"""iOS redesign 02 (owner approved 12 Dec, 10:12 PM): the listening arc runs the full 10 to 2
o'clock across the top, a slim 30 px band in system purple with 25 short equaliser bars and the
same soft drop shadow, still the only listening signal. Its overlay box must hold the whole band
and shadow, and stays a modest PSRAM buffer (the spec's budget: about 220 KB)."""
import math
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
S = (FW / "sprites.c").read_text()
H = (FW / "sprites.h").read_text()


def define(name, src=S):
    return re.search(rf"#define {name}\s+\(?([-\d.]+)", src).group(1)


class ListeningArc(unittest.TestCase):
    def test_ten_to_two(self):
        self.assertEqual(float(define("V_A0")), 30.0)    # 2 o'clock
        self.assertEqual(float(define("V_A1")), 150.0)   # 10 o'clock
        self.assertEqual(int(define("V_BAND")), 30)
        self.assertEqual(int(define("V_FAT")), 25)
        self.assertIn("#define SPRITES_VOICE_RGB 0xBF5AF2", H)

    def test_overlay_holds_band_and_shadow(self):
        inset, band = int(define("V_INSET")), int(define("V_BAND"))
        vo_x, vo_h = int(define("VO_X")), int(define("VO_H"))
        R = 233 - inset
        rm = R - band / 2
        a0 = math.radians(30)
        end_y = 233 - rm * math.sin(a0) + band / 2           # the round ends' lowest point
        end_x = 233 + rm * math.cos(a0) + band / 2
        dy, sigma = int(define("V_SH_DY")), int(define("V_SH_R"))   # 3 box passes of r: sigma ~ r
        self.assertGreaterEqual(vo_h, end_y + dy + 2 * sigma)          # the soft shadow, to ~2 sigma
        self.assertLessEqual(vo_x, 233 - end_x + 233 - 3 - 2 * sigma)
        vo_w = 466 - 2 * vo_x
        self.assertLessEqual(vo_w * vo_h * 3, 230 * 1024)    # RGB565A8, about the spec's ~220 KB

    def test_status_row_stays_clear(self):
        """The battery and badge (y 40..88) sit just under the band's inner edge at the top."""
        inner_top = int(define("V_INSET")) + int(define("V_BAND"))
        self.assertLessEqual(inner_top, 40)

    def test_bars_white_only(self):
        """Owner, 13 Dec (sheet #42): one soft shadow under the whole arc, none per bar."""
        draw = S[S.index("static void voice_draw("):S.index("// The arc as one image on the top layer")]
        self.assertNotIn("bar_sh", draw)
        self.assertIn("vdisc(t, cx + rr * ca, cy - rr * sa, bar_r, white);", draw)

    def test_still_no_mic(self):
        draw = S[S.index("static void voice_draw("):S.index("// The arc as one image on the top layer")]
        self.assertNotIn("vmic(t", draw)


if __name__ == "__main__":
    unittest.main()
