"""iram-why (28 Dec): whether the haptic task started is said at boot, with internal free right then. On 9dc40c76 it
had not started (no haptic in the stacks line), so its "sync and Mac status" int already lacked the 10 KB stack and the
iram-2 move looked like no gain. The boot line tells the two apart."""
import unittest
from pathlib import Path

M = Path(__file__).resolve().parents[2] / "firmware" / "main"


class HapticBootLine(unittest.TestCase):
    def test_boot_line_after_start(self):
        s = (M / "main.c").read_text()
        i = s.index("esp_err_t hap_err = haptic_start();")
        j = s.index('use_log("haptic at boot: %s (err %d), int %u KB"')
        k = s.index('mem_mark("sync and Mac status");')
        self.assertLess(i, j)
        self.assertLess(j, k)


if __name__ == "__main__":
    unittest.main()
