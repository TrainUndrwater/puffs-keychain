"""The bridge's log tells what happened, never what was in it: no camera names, labels, titles, places or tool answers."""
import pathlib
import re
import sys
import unittest

HERE = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
import puffs_cameras  # noqa: E402

PRIVATE = (r"\{where\}", r"\{where\[", r"label!r", r"\['label'\]", r"out\[:", r"\['title'\]", r"title!r", r"plain!r",
           r"desc\[.line.\]", r"c\['name'\]", r"text\.strip\(\)!r")


class LogPrivate(unittest.TestCase):
    def test_no_line_carries_what_it_was_about(self):
        for f in ("puffs_cameras.py", "puffs_watch.py", "puffs_place.py", "puffs_bridge.py"):
            for n, one in enumerate((HERE / f).read_text().splitlines(), 1):
                if not re.search(r"\blog\(", one):
                    continue
                for p in PRIVATE:
                    if "cam_tag(where)" in one and p == r"\{where\}":
                        continue
                    self.assertIsNone(re.search(p, one), f"{f}:{n}")

    def test_a_camera_is_told_apart_without_its_name(self):
        a, b = puffs_cameras.cam_tag("1. Test camera"), puffs_cameras.cam_tag("2. Other camera")
        self.assertEqual(a, puffs_cameras.cam_tag("1. Test camera"))
        self.assertNotEqual(a, b)
        self.assertRegex(a, r"^cam \d{3}$")


if __name__ == "__main__":
    unittest.main()
