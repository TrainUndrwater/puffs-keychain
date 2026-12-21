"""Why the keychain restarted, in battery.log at boot (7 boots overnight 19 Dec said only "wake reason 0")."""
import pathlib, unittest

MAIN = (pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main" / "main.c").read_text()


class ResetCause(unittest.TestCase):
    def test_logged_at_boot_next_to_the_wake_line(self):
        i = MAIN.index('"boot (wake reason %d) build %.32s"')
        self.assertIn("batlog_reset_cause();", MAIN[i:i + 400])

    def test_names_and_crash_summary(self):
        fn = MAIN[MAIN.index("static void batlog_reset_cause(void)"):]
        fn = fn[:fn.index("\n}\n")]
        self.assertIn("esp_reset_reason()", fn)
        self.assertIn("esp_core_dump_get_summary(sum)", fn)
        self.assertIn("batlog(b);", fn)
        # the stored crash in full: cause, address, frames past the first four (20 Dec 13:09 panics stopped in LVGL)
        self.assertIn('"crash detail: cause %lu vaddr 0x%08lx%s bt"', fn)
        self.assertIn("i < 16", fn)
        self.assertIn("batlog(d);", fn)
        self.assertNotIn("ESP_LOG", fn)   # nothing to serial
        for n in ("panic", "int_wdt", "task_wdt", "wdt", "brownout", "sw", "poweron", "usb", "deepsleep"):
            self.assertIn(f'return "{n}";', MAIN)


if __name__ == "__main__":
    unittest.main()
