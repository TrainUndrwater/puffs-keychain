"""The Faces switcher's feel on 30441abf (27 Dec: judged smooth) is the floor: a later build
whose real-use median falls more than 9% under it is flagged."""
import importlib.util
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("fps_report", ROOT / "tools" / "fps_report.py")
fr = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fr)


class Reference(unittest.TestCase):
    def test_switcher_is_a_reference(self):
        self.assertIn("pals glide", fr.REFERENCE)
        self.assertGreaterEqual(fr.REFERENCE["pals glide"], 45)

    def test_below_is_flagged(self):
        seen = {("pals glide", "b2"): [30.0, 31.0, 32.0]}
        out = fr.report(seen, ["b2"])
        self.assertIn("BELOW REFERENCE: pals glide", out)

    def test_at_reference_is_not(self):
        seen = {("pals glide", "b2"): [48.0, 50.0, 52.0]}
        self.assertNotIn("BELOW REFERENCE", fr.report(seen, ["b2"]))


if __name__ == "__main__":
    unittest.main()
