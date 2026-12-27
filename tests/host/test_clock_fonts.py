"""The voice notes clock fonts: Inter SemiBold from @fontsource/inter under the OFL (docs/licenses/Inter-OFL.txt),
digits all one width so the running time doesn't shake, and no build-machine paths in the header."""
import pathlib
import re
import unittest

MAIN = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


class ClockFonts(unittest.TestCase):
    def test_license_widths_and_header(self):
        self.assertTrue((MAIN.parents[1] / "docs" / "licenses" / "Inter-OFL.txt").exists())
        for size in (62, 85):
            s = (MAIN / f"inter_semibold_{size}_clock.c").read_text()
            head = s[:600]
            self.assertIn("OFL 1.1", head, size)
            self.assertNotRegex(head, r"/tmp/|/Users/", size)
            adv = [int(a) for a in re.findall(r"\.adv_w = (\d+)", s)][1:11]
            self.assertEqual(len(set(adv)), 1, size)


if __name__ == "__main__":
    unittest.main()
