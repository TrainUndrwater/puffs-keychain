"""27 Dec 2026: Meta's characters are out; the pictures show the owner's own. The old art and its
file names must not come back, and every picture the docs name must exist."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GONE = ("avatar/sheets", "avatar/nav", "avatar/characters.html", "docs/guide-images/shots/zombie-home.webp",
        "docs/guide-images/shots/v2-face.webp", "docs/guide-images/shots/watching.png", "docs/guide-images/renders/characters.webp")
DOCS = ("README.md", "docs/GUIDE.md", "docs/BUILDING.md", "docs/guide.html")


class OwnCharacters(unittest.TestCase):
    def test_old_art_is_gone(self):
        self.assertEqual([p for p in GONE if (ROOT / p).exists()], [])

    def test_docs_do_not_name_old_characters(self):
        for d in DOCS:
            self.assertNotRegex((ROOT / d).read_text(), r"(?i)\b(tansy|flurry|zombie|monster|moss)\b", d)

    def test_pictures_exist(self):
        for d in DOCS:
            for m in re.findall(r"(?:docs/)?guide-images/[\w./-]+\.(?:png|jpg|webp|mp4)", (ROOT / d).read_text()):
                self.assertTrue((ROOT / "docs" / m.removeprefix("docs/")).exists(), (d, m))

    def test_guide_moves_all_four(self):   # moving versions of all four on the page about faces
        g = (ROOT / "docs/faces.html").read_text() + (ROOT / "docs/guide.html").read_text()
        for n in ("pip", "bramble", "marky", "ollie"):
            self.assertIn(f"motion/face-{n}.mp4", g)
        for v in re.findall(r"<video[^>]*>", g):   # silent, nothing downloaded up front, a still to show first
            for a in ("muted", "playsinline", 'preload="none"', "poster="):
                self.assertIn(a, v)
        self.assertLess(sum(p.stat().st_size for p in (ROOT / "docs/guide-images/motion").iterdir()), 4_000_000)

    def test_art_has_its_own_license(self):
        self.assertIn("All rights reserved", (ROOT / "ART-LICENSE.md").read_text())
        self.assertIn("ART-LICENSE.md", (ROOT / "README.md").read_text())


if __name__ == "__main__":
    unittest.main()
