"""19 Dec (Alerts pull at 23 fps): ui_meas lines split render time into drawing and LVGL's wait for the panel's
SPI, so a slow open shows whether the cost is drawing (e.g. reading a big PSRAM picture) or sending."""
import unittest
from pathlib import Path

M = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "ui_meas.c").read_text()


class FlushWaitSplit(unittest.TestCase):
    def test(self):
        self.assertIn("LV_EVENT_FLUSH_WAIT_START", M)
        self.assertIn("LV_EVENT_FLUSH_WAIT_FINISH", M)
        self.assertIn("render %d ms: draw %d, flush wait %d)", M)   # and the redraw size (20 Dec)
        self.assertIn("s_wait_us = s_render_us = 0;", M)


if __name__ == "__main__":
    unittest.main()
