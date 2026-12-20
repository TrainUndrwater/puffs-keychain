"""19 Dec 5:06 and 5:17 PM: two panics in the lvgl task (lv_obj_mark_layout_as_dirty <- lv_obj_remove_flag <-
under_refr_cb, watch.c, 798b809). Home's screen was hidden under the settled Alerts list; un-hiding it (the Nest player
opened, so the list was no longer settled) crashed: LVGL 9.4's lv_obj_remove_flag(.., HIDDEN) marks the parent's layout
dirty, and a screen has no parent (lv_obj.c:311 -> lv_obj_pos.c:295, a NULL dereference). Rule: never hide a screen
(the active one, or one held from lv_screen_active()); hide what is on it instead."""
import re
import unittest
from pathlib import Path

MAIN = Path(__file__).resolve().parents[2] / "firmware" / "main"


class NeverHideAScreen(unittest.TestCase):
    def test(self):
        for f in sorted(MAIN.glob("*.c")):
            src = f.read_text(errors="replace")
            self.assertNotRegex(src, r"lv_obj_add_flag\(\s*lv_screen_active\(\)\s*,\s*LV_OBJ_FLAG_HIDDEN", f.name)
            # a variable set from lv_screen_active() and then hidden
            for var in set(re.findall(r"(\w+)\s*=\s*lv_screen_active\(\)", src)):
                hid = re.search(rf"lv_obj_add_flag\(\s*{var}\s*,\s*LV_OBJ_FLAG_HIDDEN", src)
                self.assertIsNone(hid, f"{f.name}: hides the screen held in {var}; un-hiding a screen crashes LVGL 9.4")


if __name__ == "__main__":
    unittest.main()
