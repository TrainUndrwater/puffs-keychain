"""iram-2 (28 Dec): the haptic task's 10 KB stack is in PSRAM, ~10 KB of internal RAM back for good. Safe only if
the task never touches flash (spi_flash asserts an internal stack with the cache off): the measured resonance is
saved by a one-shot internal-stack task, and the lazy NVS reads it can reach are done at start, before it runs.
Its least stack left and worst buzz start latency are still said with the hourly stacks line."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
M = ROOT / "firmware" / "main"


def body(src, sig):
    s = src[src.index(sig):]
    return s[:s.index("\n}\n")]


class HapticPsramStack(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.h = (M / "haptic.c").read_text()

    def test_stack_in_psram_same_size_priority_core(self):
        self.assertIn('xTaskCreatePinnedToCoreWithCaps(haptic_task, "haptic", 10240, NULL, 11, &s_task, 1, MALLOC_CAP_SPIRAM)',
                      self.h)
        self.assertIn('ESP_LOGI(TAG, "stack in PSRAM");', self.h)
        self.assertIn('static const char *TAG = "haptic";', self.h)

    def test_external_stacks_allowed(self):
        d = (ROOT / "firmware" / "sdkconfig.defaults").read_text()
        self.assertIn("\nCONFIG_SPIRAM_ALLOW_STACK_EXTERNAL_MEMORY=y\n", d)

    def test_task_never_touches_flash(self):
        task = body(self.h, "static void haptic_task(void *arg)")
        self.assertNotRegex(task, r"nvs_|esp_partition|spi_flash|esp_flash")
        # what the task reaches: no NVS write in res_measure, it hands off to an internal-stack task
        rm = body(self.h, "static void res_measure(bool force)")
        self.assertNotIn("nvs_", rm)
        self.assertIn("res_save_later(per);", rm)
        later = body(self.h, "static void res_save_later(int per)")
        self.assertIn('xTaskCreate(res_save_task, "hap_save", 3072,', later)   # plain create: internal stack
        self.assertNotIn("WithCaps", later)

    def test_lazy_nvs_reads_done_before_the_task(self):
        start = body(self.h, "static esp_err_t haptic_bring_up(void)\n{")
        warm = [start.index(x) for x in ("hx_ed_load();", "(void)audio_incognito();", "(void)audio_click_volume();")]
        self.assertLess(max(warm), start.index("xTaskCreatePinnedToCoreWithCaps(haptic_task"))

    def test_stacks_line_still_has_it(self):
        t = (M / "iram_trip.c").read_text()
        poll = body(t, "void iram_stacks_poll(void)")
        self.assertIn('stack_lines("stacks left", true);', poll)
        self.assertIn("haptic_stack_left()", poll)
        self.assertIn("haptic_start_worst_us()", poll)

    def test_start_latency_timed(self):
        self.assertRegex(self.h, r"static BaseType_t q_put\(const int \*v\)")
        for f in ("void haptic_play(haptic_id_t id)", "bool haptic_play_events(const hx_pattern_t *p)"):
            self.assertIn("q_put(&v)", body(self.h, f))
        self.assertIn("if (lat > s_lat_worst_us) s_lat_worst_us = lat;", body(self.h, "static void haptic_task(void *arg)"))


if __name__ == "__main__":
    unittest.main()
