"""Listening arc (owner, 13 Dec 2:20 PM): "Equalizer bars need to be taller. Drop shadow lighter,
too harsh now." Bars reach 1 px from the band's edge (was 2) and the voice lifts them 30% more;
the arc's shadow is half as dark. The bars still never leave the band."""
import unittest
from pathlib import Path

S = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "sprites.c").read_text()


class EqBars(unittest.TestCase):
    def test_taller(self):
        self.assertIn("#define V_BAR_EDGE 0.5f", S)   # 1.0 until 17 Dec 7:05 PM (taller and thicker)
        self.assertIn("#define V_BAR_GAIN 1.3f", S)
        self.assertIn("float target = lvl * weight * V_BAR_GAIN", S)
        self.assertIn("float maxhl = V_BAND / 2.0f - V_BAR_EDGE;", S)   # square ends: no cap to leave room for

    def test_still_inside_the_band(self):
        self.assertIn("float rlo = ri + V_BAR_EDGE, rhi = sqrtf((R - V_BAR_EDGE) * (R - V_BAR_EDGE) - hw * hw);", S)
        self.assertIn("float r0 = fmaxf(rm - hl, rlo), r1 = fminf(rm + hl, rhi);", S)
        self.assertIn("float p = pos[i] < 0 ? 0 : pos[i] > 1.15f ? 1.15f : pos[i];", S)

    def test_no_shadow(self):
        """the shadow was halved on 13 Dec, and gone on 17 Dec (#10: bars straight on black)"""
        self.assertNotIn("V_SH_OPA", S)
