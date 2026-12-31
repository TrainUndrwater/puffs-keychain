"""27 Dec (only the last 1-2 apps kept, everything else loads on open): no Settings warm any more. It drew
the whole panel 30 s after boot into a throwaway 212-424 KB PSRAM picture; now the first open draws it. Every
Settings open still logs its fps, and the pal's row picture is baked once Settings has slid in."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
NAV = (ROOT / "firmware" / "main" / "nav.c").read_text()


def body(start):
    i = NAV.index(start)
    return NAV[i:NAV.index("\n}\n", i)]


class SettingsNotWarmed(unittest.TestCase):
    def test_no_warm_at_boot(self):
        self.assertNotIn("static void settings_warm(lv_timer_t *t)", NAV)
        self.assertNotIn("lv_timer_create(settings_warm", NAV)
        self.assertNotIn("lv_snapshot_take(s_settings", NAV)
        self.assertNotIn("s_settings_warm", NAV)
        self.assertNotIn('"settings warm:', NAV)
        self.assertNotIn("settings_warm", body("void nav_init(lv_obj_t *home)"))

    def test_pal_row_baked_at_the_open(self):
        t = body("static void settings_up(void)   // every open")
        self.assertIn("lv_timer_create(pal_row_bake_cb, PAL_ROW_BAKE_MS, NULL)", t)
        self.assertLess(NAV.index("#define PAL_ROW_BAKE_MS"), NAV.index("static void tile_open(int which)\n{"))
        self.assertLess(NAV.index("static void pal_row_bake_cb(lv_timer_t *t);"), NAV.index("static void tile_open(int which)\n{"))

    def test_open_is_measured(self):
        self.assertIn('use_log("panel settings: %.1f fps', NAV)
        self.assertIn("panel_meas_begin(target);", NAV)
        self.assertIn("    panel_meas_end(a->var);\n", NAV)


if __name__ == "__main__":
    unittest.main()
