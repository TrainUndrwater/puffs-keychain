"""Equalizer bars anti-aliased (person, 18 Dec: "the equalizer lines are super jagged ... make sure the
lines, especially the horizontal lines, are high resolution"). sprites.c's vbar, compiled on the host:
a bar at a slant has partly covered pixels along every edge (sides and square ends), a fully covered
inside, and nothing outside; a bar a fraction longer shows it in its end pixels (sub-pixel lengths)."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

S = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "sprites.c").read_text()
W = H = 120


class EqAntialias(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        a = S.index("typedef struct { uint16_t *px; uint8_t *a; int w, h; } vtarget_t;")
        b = S.index("static void vdisc(") if "static void vdisc(" in S else S.index("// The mic glyph")
        code = ("#include <stdint.h>\n#include <stdbool.h>\n#include <string.h>\n#include <math.h>\n#include <stddef.h>\n"
                + S[a:b] + "\nvoid bar(uint16_t *p, uint8_t *al, int w, int h, float cx, float cy, float ca, float sa,"
                " float r0, float r1, float hw) { vtarget_t t = { p, al, w, h }; vbar(&t, cx, cy, ca, sa, r0, r1, hw, 0x1234); }\n")
        cls.tmp = tempfile.TemporaryDirectory()
        c, so = Path(cls.tmp.name) / "vb.c", Path(cls.tmp.name) / "vb.so"
        c.write_text(code)
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(c), "-lm"], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.L.bar.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int, ctypes.c_int] + [ctypes.c_float] * 7

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def render(self, deg, r0, r1, hw=6.0):
        import math
        px = (ctypes.c_uint16 * (W * H))()
        al = (ctypes.c_uint8 * (W * H))()
        a = math.radians(deg)
        self.L.bar(px, al, W, H, 60.0, 110.0, math.cos(a), math.sin(a), r0, r1, hw)
        return al

    def test_edges_soft_inside_full(self):
        al = self.render(63.0, 40.0, 79.0)     # a 12 x 39 bar, slanted like one near 1 o'clock
        vals = list(al)
        partial = [v for v in vals if 0 < v < 255]
        self.assertGreater(len(partial), 60)                     # soft edges all round, not stair steps
        full = sum(1 for v in vals if v == 255)
        self.assertTrue(12 * 39 * 0.75 < full < 12 * 39)         # the inside fully purple
        self.assertAlmostEqual(sum(vals) / 255, 12 * 39, delta=12 * 39 * 0.03)   # the area is the bar's

    def test_square_ends_soft_too(self):
        al = self.render(90.0, 40.3, 78.7)     # upright: the flat ends sit mid-pixel
        top = [al[(110 - 79) * W + x] for x in range(54, 66)]   # the row the outer end cuts through
        self.assertTrue(all(0 < v < 255 for v in top), top)
        side = [al[(110 - 60) * W + x] for x in range(50, 70)]
        self.assertEqual(side.count(255), 12)                    # 12 px wide on whole pixels: crisp

    def test_sub_pixel_length(self):
        a, b = self.render(90.0, 40.0, 78.0), self.render(90.0, 40.0, 78.4)
        self.assertGreater(sum(b), sum(a))                       # 0.4 px longer shows, not rounded away

    def test_wired(self):
        self.assertIn("vbar(t, cx, cy, ca, sa, r0, r1, hw, purple);", S)
        self.assertIn("if (a8 > arow[x]) { arow[x] = a8; row[x] = c; }", S)


if __name__ == "__main__":
    unittest.main()
