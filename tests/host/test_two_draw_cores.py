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
        self.assertIn('xTaskCreatePinnedToCoreWithCaps(capture_task, "capture", 6144, NULL, 10, NULL, 1, MALLOC_CAP_SPIRAM);', a)


class WakeWordOff(unittest.TestCase):
    """Owner, 16 Dec 10:57 (card "Turn it off"): the wake word is off in the shipped build; BOOT still asks."""
    def test_off_in_build(self):
        cfg = (FW / "config" / "m6-wake.cfg").read_text()
        self.assertIn("# CONFIG_PUFFS_WAKE_WORD is not set", cfg)
        self.assertNotIn("\nCONFIG_PUFFS_WAKE_WORD=y", cfg)

    def test_nothing_else_needs_it(self):
        main = (FW / "main" / "main.c").read_text()
        self.assertIn("CONFIG_PUFFS_WAKE_WORD_OR_0 && wake_start()", main)   # only started when on
        nav = (FW / "main" / "nav.c").read_text()
        i = nav.index('"Wake word"')
        self.assertIn("#if CONFIG_PUFFS_WAKE_WORD", nav[i - 300:i])   # no Settings row that does nothing
        self.assertIn("wake_feed(mono, FRAME_SAMPLES);   // no-op unless", (FW / "main" / "audio.c").read_text())


class TallerStrips(unittest.TestCase):
    """16 Dec: 36-line strips (chat scroll 52 -> 41 ms a frame) once the wake word's RAM was free."""
    def test_36(self):
        self.assertIn("\nCONFIG_PUFFS_LCD_BUF_LINES=36", (FW / "config" / "m5-talk.cfg").read_text())
        m = (Path(__file__).resolve().parents[2] / "tests" / "host" / "test_margin.py").read_text()
        self.assertIn("GAP, LINES = 8, 36", m)
