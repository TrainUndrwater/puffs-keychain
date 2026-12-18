"""PUI speaker preset (owner fitted the PUI ASE02008MS-LW100-R on 17 Dec; tuned from its datasheet,
not measured): the bridge shapes voice for it by default, without the stock speaker's corrections."""
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "companion"))
import speaker_eq  # noqa: E402

B = (ROOT / "companion" / "puffs_bridge.py").read_text()


class PuiPreset(unittest.TestCase):
    def test_preset(self):
        s = speaker_eq.settings("pui")
        self.assertEqual(s["peak_db"], 0.0)       # no stock 1.8 kHz cut
        self.assertEqual(s["harsh_db"], 0.0)      # no stock 2.8 kHz fill
        self.assertEqual(s["highpass_hz"], 600)   # guards the 0.3 mm Xmax
        self.assertEqual(s["highpass_order"], 4)
        self.assertEqual(s["warmth_hz"], 800)

    def test_default(self):
        self.assertIn('"speaker_eq": "pui"', B)
        self.assertIn('cfg.get("speaker_eq", "pui")', B)

    def test_warm_unchanged(self):
        self.assertEqual(speaker_eq.WARM["peak_db"], -7.0)   # stock preset kept for going back


if __name__ == "__main__":
    unittest.main()
