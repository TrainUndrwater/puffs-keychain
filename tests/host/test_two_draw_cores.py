"""Owner, 16 Dec: "begin work on using both cores". Two LVGL draw threads; what they share is locked."""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware"


class OneDrawThread(unittest.TestCase):
    """Two draw units were measured slower (chat scroll 75-104 ms a frame against 24-53 with one,
    16 Dec 10:16): one unit, its stack in internal RAM as LVGL makes it, no glyph lock."""
    def test_config(self):
        d = (FW / "sdkconfig.defaults").read_text()
        self.assertIn("CONFIG_LV_DRAW_SW_DRAW_UNIT_CNT=1", d)
        self.assertFalse((FW / "main" / "lvthread.c").exists())


class WakeOnSecondCore(unittest.TestCase):
    """Owner, 16 Dec 9:38: wake-word listening moves to the second core; capture (10) stays above it."""
    def test_switch(self):
        k = (FW / "main" / "Kconfig.projbuild").read_text()
        i = k.index("config PUFFS_WAKE_CORE")
        self.assertIn("default 1", k[i:i + 300])
        w = (FW / "main" / "wake.c").read_text()
        self.assertIn('xTaskCreatePinnedToCoreWithCaps(wake_task, "wake", 8192, NULL, 5, NULL, CONFIG_PUFFS_WAKE_CORE, MALLOC_CAP_SPIRAM)', w)
        a = (FW / "main" / "audio.c").read_text()
        self.assertIn('xTaskCreatePinnedToCore(capture_task, "capture", 4096, NULL, 10, NULL, 1);', a)
