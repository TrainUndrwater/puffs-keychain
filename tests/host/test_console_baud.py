"""The console runs at 921600 (22 Dec speed work): log lines hold their task an eighth as long as at 115200."""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


class ConsoleBaud(unittest.TestCase):
    def test_fast_console_and_tools_match(self):
        d = (ROOT / "firmware" / "sdkconfig.defaults").read_text()
        self.assertIn("CONFIG_ESP_CONSOLE_UART_BAUDRATE=921600", d)
        self.assertIn("CONFIG_ESP_CONSOLE_UART_CUSTOM=y", d)   # (the speed is only settable on a custom console)
        for t in ("perf_run.py", "haptic_cal.py"):
            src = (ROOT / "tools" / t).read_text()
            self.assertIn("921600", src, t)
            self.assertNotIn("115200", src, t)


if __name__ == "__main__":
    unittest.main()
