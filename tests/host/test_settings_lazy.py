"""28 Dec (boot-lean 3): Settings' 7 pages and the character card's picture are built at Settings' first open, not
at boot, and kept after it. Every way in shows a page through m_show, which makes it; the brightness Settings used to
read while building is read at boot; everything outside Settings that touches its objects copes with them missing."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
NAV = (FW / "nav.c").read_text()


def func(head):
    i = re.search(re.escape(head) + r"[^\n;]*\n\{", NAV).start()
    return NAV[i:NAV.index("\n}\n", i)]


class LazySettings(unittest.TestCase):
    def test_not_at_boot(self):
        init = func("void nav_init(lv_obj_t *home)")
        self.assertNotIn("build_settings();", init)
        self.assertIn("bright_load();", init)   # main.c sets the panel from nav_brightness() at boot
        self.assertIn('nvs_get_u8(n, "bright", &v);', func("static void bright_load(void)"))
        self.assertNotIn('"bright"', func("static void build_settings(void)"))

    def test_made_where_every_way_in_goes(self):
        self.assertIn("settings_ensure();", func("static void m_show(int page)"))
        ens = func("static void settings_ensure(void)")
        self.assertIn("if (s_settings) return;", ens)
        self.assertIn("build_settings();", ens)
        self.assertIn("theme_apply(s_settings);", ens)   # light mode: as theme_apply_all would have
        self.assertIn('"settings: built at its first open in %d ms"', ens)
        # every place that shows Settings calls m_show first
        tile = NAV[NAV.index("case TILE_SETTINGS:"):]
        self.assertLess(tile.index("m_show(0);"), tile.index("go(s_settings"))
        back = func("void nav_hlab_to_settings(void)")
        self.assertLess(back.index("m_show(MP_HOME);"), back.index("pl_swap(&s_pl, s_settings);"))
        self.assertEqual(NAV.count("go(s_settings"), 1)

    def test_outside_callers_guarded(self):
        self.assertIn("if (!s_voice_val) return;", func("static void voices_show(void)"))
        self.assertIn("if (!s_set_chime) return;", func("static void chimes_show(void)"))
        self.assertIn("if (s_ai_val)", func("static void ai_checks_show(void)"))
        self.assertIn("if (!d->fresh || !s_bat_pct) return;", func("static void battery_page_show("))
        self.assertIn("if (!s_bb_val) return;", func("static void bat_bar_show("))
        self.assertIn("if (!s_pal_row_img) return;", func("static void pal_row_bake(void)"))   # the face picture
        self.assertIn("if (s_vol_val)", NAV[NAV.index("void nav_volume_changed(void)"):][:300])
        self.assertIn("if (pl->fill)", func("static void pill_show(pill_t *pl)"))
        self.assertIn("if (s_settings) lv_obj_set_style_translate_x(s_settings", func("static void hlab_slide_exec("))
        self.assertIn("return s_settings && s_panel == s_settings", func("bool nav_voice_page_on_top(void)"))
        self.assertIn("s_panel == s_settings) settings_tick();", NAV)


if __name__ == "__main__":
    unittest.main()


class NoPanelIsNotSettings(unittest.TestCase):
    """28 Dec 7:46 PM: first boot panicked in settings_tick: s_panel (no panel) == s_settings (not built yet), both NULL."""

    def test_every_settings_compare_needs_it_built(self):
        import re
        from pathlib import Path
        src = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "nav.c").read_text()
        for m in re.finditer(r"s_panel\s*==\s*s_settings", src):
            line = src[src.rfind("\n", 0, m.start()) + 1: src.find("\n", m.end())]
            self.assertIn("s_settings &&", line, line.strip())
        self.assertIn("if (s_settings && s_panel == s_settings) settings_tick();", src)
