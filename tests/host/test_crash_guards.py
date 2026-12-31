"""21 Dec crashes on 93f4b0b, decoded with its ELF: 4:46 PM, newlib made the stdout lock as the light dot let go and
internal RAM was out (abort); 5:15 PM, the main task's stack ran out. Guards and the numbers to watch them by."""
import pathlib
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
rd = lambda n: (FW / n).read_text()


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


class CrashGuards(unittest.TestCase):
    def test_stdout_lock_made_at_boot_and_sleep_log_quiet(self):
        m = body(rd("main.c"), "void app_main(void)")
        i = m.index("fflush(stdout);")
        self.assertLess(i, m.index("nvs_flash_init()"))
        self.assertIn('esp_log_level_set("sleep", ESP_LOG_NONE);', m[:m.index("nvs_flash_init()")])

    def test_dot_exit_never_logs(self):
        f = body(rd("pwrsleep.c"), "bool pwrsleep_light(bool on)")
        off = f[f.index("if (!on) {"):]
        off = off[:off.index("return true;")]
        for bad in ("ESP_LOG", "use_log(", "printf("):
            self.assertNotIn(bad, off)
        self.assertIn("s_exit_free = (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024);", off)

    def test_numbers_in_the_log(self):
        m = rd("main.c")
        self.assertIn("nap %u taps %u mstk %u", m)
        self.assertIn("(unsigned)uxTaskGetStackHighWaterMark(NULL));", m)
        self.assertIn("iram at exit %u KB (blk %u)", m)
        self.assertIn("char line[240];", m)

    def test_main_stack_has_room(self):   # 9d3339a overflowed main 22 s after boot (7:22 PM) and was rolled back
        d = (FW.parent / "sdkconfig.defaults").read_text()
        self.assertIn("\nCONFIG_ESP_MAIN_TASK_STACK_SIZE=7168\n", d)   # 6.5 KB since 27 Dec (iram-1): 4.7 KB used at worst
        self.assertIn("static EXT_RAM_BSS_ATTR char line[240];", rd("main.c"))

    def test_volume_bar_not_drawn_on_main(self):
        f = body(rd("hw_volume.c"), "void hw_volume_event(int arg, bool woke_screen)")
        self.assertNotIn("bar_show(", f)
        self.assertIn("lv_async_call(ui_cb, NULL);", rd("hw_volume.c"))


if __name__ == "__main__":
    unittest.main()
