"""The memory tour (31 Dec): Puffs says who holds its slow memory when asked, and the tour visits every app there is."""
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
NAV = (ROOT / "firmware/main/nav.c").read_text()
sys.path.insert(0, str(ROOT / "tools"))


class AppMemory(unittest.TestCase):
    def test_the_step_is_named_and_all_three_lines_are_written(self):
        at = NAV.index('if (!strncmp(what, "mem", 3)')
        body = NAV[at:NAV.index("return true;", at)]
        for f in ("mem_note(w)", "mem_map(w)", "mem_census(w)"):
            self.assertIn(f, body)

    def test_the_tour_opens_every_app_of_the_table(self):
        import app_memory
        names = re.findall(r'\{ &s_\w+, "(\w+)"', NAV[NAV.index("static const app_panel_t APPS[]"):])
        cmd = {"Settings": "settings", "Haptics": "haptics", "Guide": "guide", "Pals": "pals", "Music": "music",
               "Gallery": "gallery", "Picker": "picker", "Force": "force", "Alerts": "alerts"}
        for n in names:
            if n in ("Cameras", "Notes"):   # (not in this build's drawer)
                continue
            self.assertIn(cmd[n], app_memory.APPS)


if __name__ == "__main__":
    unittest.main()
