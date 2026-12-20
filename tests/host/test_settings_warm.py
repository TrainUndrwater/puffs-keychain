"""19 Dec (owner): the first tap on Settings janked, the second was smooth. Settings is drawn once
off screen at idle after boot, and every Settings open logs its fps (first frame, open count, warm)."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
NAV = (ROOT / "firmware" / "main" / "nav.c").read_text()


class SettingsWarmBeforeFirstOpen(unittest.TestCase):
    def test_warm_draws_settings_once_at_idle(self):
        self.assertIn("lv_draw_buf_t *b = lv_snapshot_take(s_settings, cf);", NAV)   # RGB565 or L8 by room (memory audit 19 Dec)
        self.assertIn("lv_draw_buf_destroy(b);", NAV)
        self.assertIn("lv_timer_create(settings_warm, SETTINGS_WARM_MS, NULL), 1);", NAV)
        self.assertLess(NAV.index("    build_settings();\n"), NAV.index("lv_timer_create(settings_warm"))

    def test_skips_when_settings_is_open(self):
        self.assertIn("if (!s_settings || s_settings_warm || s_panel == s_settings) return;", NAV)

    def test_first_open_is_measured(self):
        self.assertIn('use_log("panel settings: %.1f fps', NAV)
        self.assertIn("panel_meas_begin(target);", NAV)
        self.assertIn("    panel_meas_end(a->var);\n", NAV)

    def test_snapshot_is_in_the_build(self):
        cfg = (ROOT / "firmware" / "sdkconfig.defaults").read_text() + (ROOT / "firmware" / "config" / "shipped.cfg").read_text()
        self.assertIn("CONFIG_LV_USE_SNAPSHOT=y", cfg)


if __name__ == "__main__":
    unittest.main()
