"""Internal RAM back from stacks and .data (27 Dec, iram-1): main 8 -> 6.5 KB, swdraw 6 -> 4 KB, the drawer editor's
state (nav.c s_de, 3.6 KB) in PSRAM. Each keeps 1.5 KB over the worst "stacks left" seen (main 3456 B left of 8192,
swdraw 4160 of 6144, 27 Dec log). haptic (10 KB, a 7 KB overflow on 21 Dec) and ota_write (writes flash) are unchanged.
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware"
M = FW / "main"


def cfg(key):
    d = (FW / "sdkconfig.defaults").read_text()
    return int(re.search(r"\n" + key + r"=(\d+)\n", d).group(1))


class IramStacks(unittest.TestCase):
    def test_main_stack_keeps_spare_over_worst_seen(self):
        self.assertEqual(cfg("CONFIG_ESP_MAIN_TASK_STACK_SIZE"), 7168)
        self.assertGreaterEqual(7168 - (6656 - 1008), 1500)   # 29 Dec: 1008 B left of 6656, an alert over Music

    def test_swdraw_stack_keeps_spare_over_worst_seen(self):
        self.assertEqual(cfg("CONFIG_LV_DRAW_THREAD_STACK_SIZE"), 4096)
        self.assertGreaterEqual(4096 - (6144 - 4160), 1536)

    def test_event_task_keeps_1_kb_over_worst_seen(self):
        """28 Dec: sys_evt (every Wi-Fi and IP event) had 656 of 3584 bytes left, 920 a day earlier: the boot join's log
        lines were on its stack, and the boot scan's locals under every other event."""
        self.assertGreaterEqual(cfg("CONFIG_ESP_SYSTEM_EVENT_TASK_STACK_SIZE") - (3584 - 656), 1024)
        s = (M / "sync.c").read_text()
        ev = s[s.index("static void __attribute__((noinline)) boot_scan_done(void)\n{"):s.index("esp_err_t sync_init(void)")]
        self.assertIn("static EXT_RAM_BSS_ATTR char s_evt_line[240];", s)
        self.assertNotIn("char line[", ev)
        self.assertEqual(ev.count('use_log("%s", s_evt_line);'), 3)

    def test_haptic_and_ota_write_unchanged(self):
        self.assertIn('"haptic", 10240,', (M / "haptic.c").read_text())
        self.assertIn('"ota_write", 6144,', (M / "ota.c").read_text())

    def test_drawer_edit_state_in_psram(self):
        n = (M / "nav.c").read_text()
        self.assertIn("} EXT_RAM_BSS_ATTR s_de;", n)
        self.assertNotIn("s_de = { .held = -1 }", n)
        begin = n[n.index("static void drawer_edit_begin(void)\n{"):]
        begin = begin[:begin.index("\n}\n")]
        self.assertIn("s_de.held = -1;", begin)   # the old initializer, now at each edit's start
        self.assertIn("return esp_ptr_external_ram(&s_de);", n)

    def test_boot_line(self):
        self.assertIn('"iram: stacks main %u B, swdraw %u B', (M / "main.c").read_text())


if __name__ == "__main__":
    unittest.main()
