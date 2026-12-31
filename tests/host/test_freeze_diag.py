"""Freeze restarts on battery (13 Dec 1:20, 1:28, 1:33 PM): the main loop waited 20 s for the
display lock. Now the holder is named, the battery number never waits forever, every freeze on
record goes to serial at boot, and LVGL is back on FreeRTOS (its draw thread) as before 13 Dec."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware"
M = FW / "main"


def body(src, head):
    t = src[src.index(head):]
    return t[:t.index("\n}\n")]


class FreezeDiag(unittest.TestCase):
    def test_every_display_lock_is_watched(self):
        cm = (M / "CMakeLists.txt").read_text()
        self.assertIn('"lockwatch.c"', cm)
        self.assertIn('"-Wl,--wrap=bsp_display_lock" "-Wl,--wrap=bsp_display_unlock"', cm)
        lw = (M / "lockwatch.c").read_text()
        self.assertIn("esp_err_t __wrap_bsp_display_lock(uint32_t timeout_ms)", lw)
        self.assertIn("if (e == ESP_OK && s_depth++ == 0)", lw)   # recursive: the first take marks the holder
        self.assertIn("if (s_depth > 0 && --s_depth == 0) s_holder = NULL;", lw)

    def test_freeze_names_the_holder_and_next_boot_logs_it(self):
        m = (M / "main.c").read_text()
        sc = body(m, "static void stall_check(void *arg)")
        self.assertIn("lockwatch_get(s_froze_holder", sc)
        self.assertLess(sc.index("lockwatch_get("), sc.index("esp_restart();"))
        self.assertIn("esp_backtrace_print_all_tasks(16);", sc)
        self.assertIn("static RTC_NOINIT_ATTR char s_froze_holder[16];", m)
        self.assertIn('storage_event("boot: the display lock was held by', m)
        self.assertIn("held by %s\",", body(m, "static bool screen_lock(const char *where)"))

    def test_battery_number_never_waits_forever(self):
        b = body((M / "avatar.c").read_text(), "void avatar_set_battery(int percent, bool charging)")
        self.assertIn("if (bsp_display_lock(2000) != ESP_OK) return;", b)
        self.assertNotIn("bsp_display_lock(-1)", b)
        # the cache only moves once the lock is ours, so a missed pass is tried again
        self.assertLess(b.index("bsp_display_lock(2000)"), b.index("last_p = percent;"))

    def test_every_freeze_on_record_at_boot(self):
        m = (M / "main.c").read_text()
        self.assertIn('storage_events_grep("restarted after", 40);', m)
        g = body((M / "storage.c").read_text(), "void storage_events_grep(const char *what, int max)")
        self.assertIn('"/puffs/events.old"', g)
        self.assertIn('"/puffs/events.log"', g)

    def test_lvgl_on_freertos_with_its_draw_thread(self):
        d = (FW / "sdkconfig.defaults").read_text()
        self.assertIn("\nCONFIG_LV_OS_FREERTOS=y\n", d)
        self.assertNotIn("\nCONFIG_LV_OS_NONE=y", d)
        self.assertGreaterEqual(int(re.search(r"\nCONFIG_LV_DRAW_THREAD_STACK_SIZE=(\d+)", d).group(1)), 4096)   # 4 KB since 27 Dec (iram-1): 2 KB used at worst
        m = (M / "main.c").read_text()
        self.assertIn('xTaskGetHandle("swdraw");', m)
        self.assertIn("vTaskPrioritySet(sw, SWDRAW_PRIO);", m)
        self.assertIn("swdraw stack left %u B of %u", m)


class FlushWatch(unittest.TestCase):
    """The perf thread's points (13 Dec): a failed panel write made LVGL redraw in a tight loop
    holding the lock; the adapter waits for "sent" with no timeout; a layer with no memory spun."""

    def test_wrapped(self):
        cm = (M / "CMakeLists.txt").read_text()
        self.assertIn('"flushwatch.c"', cm)
        for f in ("esp_lcd_panel_draw_bitmap", "esp_lcd_panel_io_register_event_callbacks", "lv_draw_layer_alloc_buf"):
            self.assertIn(f'"-Wl,--wrap={f}"', cm)

    def test_failed_write_backs_off(self):
        b = body((M / "flushwatch.c").read_text(), "esp_err_t __wrap_esp_lcd_panel_draw_bitmap(")
        self.assertIn("vTaskDelay(pdMS_TO_TICKS(s_fail_row >= 10 ? 20 : 1));", b)
        self.assertIn("s_fail_total == 1 || s_fail_total % 50 == 0", b)   # first, then every 50th

    def test_lost_sent_wakes_the_lvgl_task(self):
        src = (M / "flushwatch.c").read_text()
        self.assertIn("#define LATE_US 500000", src)
        c = body(src, "static void check_cb(void *arg)")
        self.assertIn("if (s_lvgl) xTaskNotifyGive(s_lvgl);", c)
        self.assertIn("s_done_seq == s_seq", c)
        self.assertIn("mine.on_color_trans_done = sent_cb;", src)
        self.assertIn("return s_their_cb ? s_their_cb(io, ev, ctx) : false;", src)

    def test_counts_in_the_perf_line_and_psram_fallback_logged(self):
        m = (M / "main.c").read_text()
        self.assertIn("panel fails %u, late %u, layer fails %u", m)
        lay = body((M / "flushwatch.c").read_text(), "void *__wrap_lv_draw_layer_alloc_buf(")
        self.assertIn("now - said > 1000000", lay)   # LVGL retries in a loop: the log is by time, not count
        d = (FW / "sdkconfig.defaults").read_text()
        self.assertIn("\nCONFIG_LV_USE_FREERTOS_TASK_NOTIFY=n\n", d)   # the adapter owns the task notification
        self.assertIn('if (board_draw_in_psram()) storage_event(', m)
        self.assertIn("s_draw_in_psram = true;", (M / "board.c").read_text())


class BootLogInPsram(unittest.TestCase):
    def test_rings_not_in_internal_ram(self):
        # the boot tail and freeze history rings (13 KB) went to internal .bss: Wi-Fi's pool (13 Dec)
        s = (M / "storage.c").read_text()
        # since 27 Dec (memory batch): from PSRAM's heap while read, not BSS
        self.assertEqual(s.count("heap_caps_malloc((size_t)n * W, MALLOC_CAP_SPIRAM)"), 1)
        self.assertEqual(s.count("heap_caps_malloc((size_t)(max + 1) * W, MALLOC_CAP_SPIRAM)"), 1)
        self.assertIn("char *line = ring[max];", s)
