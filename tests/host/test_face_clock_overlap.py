"""Owner, 23 Dec 3:02 PM: "in general, faces should always overlap with clocks" (time still readable). The converter
prints how much of the clock's digits a full-screen face covers and warns at none or most."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import sprites_to_sd as s2s  # noqa: E402

FW_DIR = Path(__file__).resolve().parents[2] / "firmware" / "main"


try:
    import PIL  # noqa: F401
except ImportError:   # the build's test venv has no Pillow; the faces venv runs this
    PIL = None


@unittest.skipIf(PIL is None, "needs Pillow (companion/.venv-faces)")
class Overlap(unittest.TestCase):
    def cell(self, top):
        from PIL import Image, ImageDraw
        im = Image.new("RGB", (466, 466))
        ImageDraw.Draw(im).rectangle((0, top, 465, 465), fill=(200, 200, 200))
        return im

    def test_coverage(self):
        lo, avg = s2s.clock_overlap([self.cell(300)])
        self.assertEqual(avg, 0)
        self.assertIn("doesn't reach", s2s.overlap_warning(lo, avg))
        lo, avg = s2s.clock_overlap([self.cell(160)])
        self.assertIsNone(s2s.overlap_warning(lo, avg))
        lo, avg = s2s.clock_overlap([self.cell(60)])
        self.assertIn("hides most", s2s.overlap_warning(lo, avg))


if __name__ == "__main__":
    unittest.main()


@unittest.skipIf(PIL is None, "needs Pillow (companion/.venv-faces)")
class FullScreenFace(unittest.TestCase):
    """23 Dec: a full-screen face keeps only its lit rows (two 434 KB frames didn't fit beside the Faces picker),
    and its Faces preview is cut round like the glass, not a square-cornered block."""
    def test_lit_rows(self):
        from PIL import Image, ImageDraw
        im = Image.new("RGB", (466, 466))
        ImageDraw.Draw(im).rectangle((0, 150, 465, 465), fill=(200, 200, 200))
        self.assertEqual(s2s.lit_top([im]), 148)
        self.assertEqual(s2s.lit_top([Image.new("RGB", (466, 466), (99, 99, 99))]), 0)

    def test_convert_crops_and_rounds(self):
        import struct
        import tempfile
        from PIL import Image, ImageDraw
        with tempfile.TemporaryDirectory() as d:
            sheet = Image.new("RGB", (466 * 3, 466))
            for i in range(3):
                ImageDraw.Draw(sheet).rectangle((i * 466, 200, i * 466 + 465, 465), fill=(220, 220, 220))
            sp = Path(d) / "x-sprites.png"
            sheet.save(sp)
            s2s.convert(sp, Path(d), "x", None, rows=1)
            hdr = (Path(d) / "puffs/sprites/x/idle.bin").read_bytes()[4:14]
            _, _, w, h, n, _ = struct.unpack("<BBHHHH", hdr)
            self.assertEqual((w, h), (466, 466 - 198))
            pv = (Path(d) / "puffs/sprites/x/preview.bin").read_bytes()
            side = struct.unpack("<H", pv[6:8])[0]
            corner = struct.unpack("<H", pv[14 + ((side - 1) * side + side - 1) * 2:][:2])[0]
            self.assertEqual(corner, 0)   # the snow's bottom corner is outside the round glass: black


class Wired(unittest.TestCase):
    def test_player_puts_a_cropped_face_on_the_bottom_edge(self):
        sp = (FW_DIR / "sprites.c").read_text()
        self.assertEqual(sp.count("if (s_h == 380 || (s_w == 466 && s_h < 466))"), 2)

    def test_convert_prints_the_check(self):
        src = (Path(__file__).resolve().parents[2] / "tools" / "sprites_to_sd.py").read_text()
        self.assertIn("if size == 466 and rows == 1:   # a full-screen face is shown 1:1: check it against the clock", src)
