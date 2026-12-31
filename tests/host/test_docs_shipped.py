"""The docs describe the keychain as shipped (20 Dec docs sweep): the 850 mAh battery, no wake word outside
the Experimental sections, Notifications on the home pull-down, and ./flash.sh 5 builds config/shipped.cfg."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]


def before_experimental(text):
    """The part of a doc above its Experimental heading (the whole doc if it has none)."""
    m = re.search(r"^#+ Experimental", text, re.M)
    return text[:m.start()] if m else text


class DocsMatchShipped(unittest.TestCase):
    def setUp(self):
        self.readme = (ROOT / "README.md").read_text()
        self.guide = (ROOT / "docs" / "GUIDE.md").read_text()
        self.page = (ROOT / "docs" / "guide.html").read_text()

    def test_battery_is_850(self):
        for name, text in (("README", self.readme), ("GUIDE.md", self.guide)):   # (the showcase page only says a battery)
            self.assertIn("850 mAh", text, name)
        for name, text in (("README", self.readme), ("GUIDE.md", self.guide), ("guide.html", self.page)):
            self.assertNotIn("320 mAh", text, name)

    def test_no_wake_word_in_current_behaviour(self):
        for name, text in (("README", self.readme), ("GUIDE.md", self.guide)):
            current = before_experimental(text)
            self.assertNotRegex(current, r"(?i)hey (puff|muse)", name)
            self.assertIn("Experimental", text, name)

    def test_pull_down_on_home_is_now(self):
        self.assertIn("pull down for Now.", self.readme)
        self.assertNotIn("pull down for Messages", self.readme)
        self.assertIn("| Pull down on home | Now: ", self.guide)

    def test_flash_5_is_the_shipped_build(self):
        self.assertIn("  5) cfg=shipped ;;", (ROOT / "firmware" / "flash.sh").read_text())

    def test_guide_md_is_not_overwritten(self):
        self.assertFalse((ROOT / "tools" / "build_guide.py").exists())   # hand-written since 20 Dec; the old generator is gone


if __name__ == "__main__":
    unittest.main()
