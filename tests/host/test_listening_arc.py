"""iOS redesign 02 (owner approved 12 Dec, 10:12 PM): the listening arc runs the full 10 to 2
o'clock across the top, a slim 30 px band in system purple with 25 short equaliser bars and the
same soft drop shadow, still the only listening signal.
Without the background (person, 17 Dec, micro-animation #10): no band, no shadow, the 25 bars alone
in purple straight on black; they unfurl from 12 o'clock with a ~6% overshoot. The overlay box must
hold every bar even at that overshoot, and is smaller than before (no shadow to hold)."""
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
        self.assertEqual(int(define("V_BAND")), 40)   # 30 until 17 Dec 7:05 PM (taller bars)
        self.assertEqual(int(define("V_FAT")), 25)
        self.assertIn("#define SPRITES_VOICE_RGB 0xBF5AF2", H)

    def test_overlay_holds_the_bars(self):
        inset, band = int(define("V_INSET")), int(define("V_BAND"))
        vo_x, vo_h = int(define("VO_X")), int(define("VO_H"))
        R = 233 - inset
        ri = R - band
        hw, edge = float(define("V_BAR_W")) / 2, float(define("V_BAR_EDGE"))
        half = math.radians(54 * 1.07)                       # the bars' half-span at the overshoot's peak
        low = math.pi / 2 - half                             # the end bars' angle above 3 / 9 o'clock
        ca, sa = math.cos(low), math.sin(low)
        rhi = math.sqrt((R - edge) ** 2 - hw * hw)
        lowest_y = 233 - (ri + edge) * sa + hw * ca          # the end bars' inner lower corner (square ends)
        leftmost_x = 233 - rhi * ca - hw * sa                # and their outer corner
        self.assertGreaterEqual(vo_h, lowest_y + 1)
        self.assertLessEqual(vo_x, leftmost_x - 1)
        self.assertEqual((vo_x, vo_h), (32, 136))           # 34 x 134 with the 7.5 px round bars
        vo_w = 466 - 2 * vo_x
        self.assertLessEqual(vo_w * vo_h * 3, 161 * 1024)    # RGB565A8: ~160 KB (156 KB with the 7.5 px round bars, ~225 KB with the band)

    def test_status_row_stays_clear(self):
        """The battery and badge (y 40..88) sit just under the band's inner edge at the top."""
        inner_top = int(define("V_INSET")) + int(define("V_BAND"))
        self.assertLessEqual(inner_top, 40)

    def test_bars_alone_on_black(self):
        """17 Dec (#10, "without the background"): purple bars, no band behind them, no shadow."""
        draw = S[S.index("static void voice_draw("):S.index("// The arc as one image on the top layer")]
        self.assertNotIn("bar_sh", draw)
        self.assertNotIn("voice_band", S)
        self.assertNotIn("shadow_make", S)
        self.assertIn("vbar(t, cx, cy, ca, sa, r0, r1, hw, purple);", draw)
        render = S[S.index("void sprites_voice_render("):]
        self.assertIn("memset(alpha, 0, (size_t)w * h);", render[:400])

    def test_still_no_mic(self):
        draw = S[S.index("static void voice_draw("):S.index("// The arc as one image on the top layer")]
        self.assertNotIn("vmic(t", draw)


if __name__ == "__main__":
    unittest.main()
