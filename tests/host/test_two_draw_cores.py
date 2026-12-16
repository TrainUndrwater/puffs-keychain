"""Owner, 16 Dec: "begin work on using both cores". Two LVGL draw threads; what they share is locked."""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware"


class TwoDrawThreads(unittest.TestCase):
    def test_config(self):
        d = (FW / "sdkconfig.defaults").read_text()
        self.assertIn("CONFIG_LV_DRAW_SW_DRAW_UNIT_CNT=2\n", d)
        self.assertIn("CONFIG_LV_DRAW_THREAD_STACK_SIZE=6144\n", d)

    def test_stacks_in_psram(self):
        cm = (FW / "main" / "CMakeLists.txt").read_text()
        self.assertIn('"-Wl,--wrap=lv_thread_init" "-u __wrap_lv_thread_init"', cm)
        self.assertIn('"lvthread.c"', cm)
        t = (FW / "main" / "lvthread.c").read_text()
        self.assertIn("tskNO_AFFINITY, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS", t)
        self.assertIn("return __real_lv_thread_init(t, name, prio, fn, stack, arg);", t)
        self.assertIn("vTaskDeleteWithCaps(NULL);", t)

    def test_glyph_cache_locked(self):
        g = (FW / "main" / "glyph_cache.c").read_text()
        body = g[g.index("__wrap_lv_font_get_bitmap_fmt_txt(lv_font_glyph_dsc_t"):]
        find = body.index("gc_find(&s_gc, font, gid);")
        self.assertLess(body.index("gc_lock();"), find)
        self.assertLess(find, body.index("gc_unlock();"))
        add = body.index("gc_add(&s_gc")
        self.assertLess(body.rindex("gc_lock();", 0, add), add)
        self.assertLess(body.index("memcpy(copy->data"), body.rindex("gc_unlock();"))

    def test_every_draw_thread_gets_priority(self):
        m = (FW / "main" / "main.c").read_text()
        self.assertIn("for (int i = 0; i < n; i++) vTaskPrioritySet(sw[i], SWDRAW_PRIO);", m)
        self.assertNotIn('xTaskGetHandle("swdraw")', m)


if __name__ == "__main__":
    unittest.main()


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
