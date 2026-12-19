"""Live view: Google's foundation-less ICE candidates are fixed before aiortc reads them (18 Dec)."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import puffs_camhelper  # noqa: E402

GOOGLE = ("v=0\r\na=candidate: 1 udp 2113939711 2001:db8::1 19305 typ host generation 0\r\n"
          "a=candidate:7 1 udp 2113939711 192.0.2.1 19305 typ host\r\n")


class SdpTest(unittest.TestCase):
    def test_missing_foundation_is_added(self):
        fixed = puffs_camhelper.fix_candidates(GOOGLE)
        self.assertIn("a=candidate:0 1 udp 2113939711 2001:db8::1 19305 typ host generation 0\r\n", fixed)
        self.assertIn("a=candidate:7 1 udp 2113939711 192.0.2.1 19305 typ host\r\n", fixed)   # well-formed: untouched

    def test_aiortc_accepts_it(self):
        try:
            from aiortc.sdp import candidate_from_sdp
        except ImportError:
            self.skipTest("aiortc lives in .venv-faces")
        for line in puffs_camhelper.fix_candidates(GOOGLE).splitlines():
            if line.startswith("a=candidate:"):
                self.assertEqual(candidate_from_sdp(line[len("a=candidate:"):]).component, 1)


if __name__ == "__main__":
    unittest.main()
