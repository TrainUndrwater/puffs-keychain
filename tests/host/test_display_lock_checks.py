"""20 Dec: board_set_rotation read `if (!bsp_display_lock(200)) return;`. bsp_display_lock returns esp_err_t (ESP_OK is 0),
so it returned when it got the lock and ran unlocked (then unlocked a lock it didn't hold) when it didn't. A lock's
result is compared with ESP_OK, never negated or used as a bool."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


class DisplayLockChecks(unittest.TestCase):
    def test_never_negated_or_bool(self):
        for f in sorted(FW.glob("*.c")):
            src = f.read_text(errors="replace")
            self.assertNotRegex(src, r"!\s*bsp_display_lock\(", f.name)
            self.assertNotRegex(src, r"if\s*\(\s*bsp_display_lock\([^)]*\)\s*\)", f.name)
            self.assertNotRegex(src, r"(&&|\|\|)\s*bsp_display_lock\([^)]*\)\s*(\)|&&|\|\|)", f.name)


if __name__ == "__main__":
    unittest.main()
