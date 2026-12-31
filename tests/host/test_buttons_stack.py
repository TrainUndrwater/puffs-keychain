"""30 Dec: the buttons task had 656 bytes of its 3072 left, in a talk. PWR is read over I2C every 20 ms, and a
failed read is logged from the driver on this task's stack (vfprintf alone takes 800 bytes): 4096, in PSRAM."""
import re
import unittest
from pathlib import Path

B = Path(__file__).resolve().parents[2] / "firmware" / "main" / "buttons.c"


class ButtonsStack(unittest.TestCase):
    def test_room_for_a_failed_reads_log(self):
        m = re.search(r'xTaskCreateWithCaps\(buttons_task, "buttons", (\d+), NULL, 5, NULL, (\w+)\)', B.read_text())
        self.assertGreaterEqual(int(m[1]), 4096)
        self.assertEqual(m[2], "MALLOC_CAP_SPIRAM")   # none of it internal RAM


if __name__ == "__main__":
    unittest.main()
