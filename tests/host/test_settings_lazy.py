"""28 Dec (boot-lean 3): Settings is built at its open, not at boot; since 31 Dec each page as it first shows, and all of it
goes once it has closed. Every way in goes through the app table, which makes it; the brightness Settings used to
read while building is read at boot; everything outside Settings that touches its objects copes with them missing."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
NAV = (FW / "nav.c").read_text()


def func(head):
    i = re.search(re.escape(head) + r"[^\n]*\n\{", NAV).start()
    return NAV[i:NAV.index("\n}\n", i)]


class LazySettings(unittest.TestCase):
    def test_not_at_boot(self):
        init = func("void nav_init(lv_obj_t *home)")
        self.assertNotIn("settings_build(", init)
        self.assertNotIn("&s_settings", init)
        self.assertIn("bright_load();", init)   # main.c sets the panel from nav_brightness() at boot
        self.assertIn('nvs_get_u8(n, "bright", &v);', func("static void bright_load(void)"))
        self.assertNotIn('"bright"', func("static void settings_build(lv_obj_t *panel)") + func("static void m_look(void)"))

    def test_a_page_at_its_first_show(self):   # its values at once, and one builder a page
        show = func("static void m_show(int page)")
        self.assertLess(show.index("m_have(page)"), show.index("s_mp_cur = page;"))
        self.assertIn("{ s_set_ticked = 0; settings_tick(); }", show)
        self.assertIn("m_have(m_parent());", func("static lv_obj_t *m_under(void)"))   # the one a swipe back shows
        pages = re.search(r"enum \{ (MP_HOME,.*?), MP_COUNT", NAV)[1].split(", ")
        made = dict(re.findall(r"\[(MP_\w+)\] = (m_\w+)", NAV))
        self.assertEqual(set(pages), set(made))
        self.assertNotIn("s_mpage[", func("static void settings_build(lv_obj_t *panel)"))
        for page, f in made.items():
            self.assertIn(f"s_mpage[{page}] = m_page();", func(f"static void {f}(void)"))

    def test_made_where_every_way_in_goes(self):
        # the app table's one way in (test_app_panels): built once, then its top list at every open
        self.assertIn("case TILE_SETTINGS: app_open(&s_settings); break;", NAV)
        self.assertIn("m_show(MP_HOME);", func("static void settings_up(void)"))
        self.assertIn('"%s: built in %d ms"', func("static void app_make(lv_obj_t *const *panel)"))
        self.assertEqual(NAV.count("s_settings = "), 0)
        back = func("void nav_hlab_to_settings(void)")
        self.assertLess(back.index("app_make(&s_settings);"), back.index("pl_swap(&s_pl, s_settings);"))
        # a page is shown only by what opened it first
        self.assertIn("{ tile_open(TILE_SETTINGS); m_show(MP_SOUND);", NAV)
        self.assertEqual(NAV.count("go(s_settings"), 0)

    def test_outside_callers_guarded(self):
        self.assertIn("if (!s_set_scroll) return;", func("static void voices_show(void)"))
        self.assertIn("if (l && strcmp(", func("static void set_if_changed("))   # every value: its page may not be built
        self.assertNotIn("lv_label_set_text", func("static void chimes_show(void)") + func("static void voices_show(void)"))
        self.assertIn("if (s_ai_val)", func("static void ai_checks_show(void)"))
        self.assertIn("if (s_mp_cur != MP_BATT || !s_bat_pct) return;", func("static void battery_page_show("))
        self.assertIn("if (!s_bb_val) return;", func("static void bat_bar_show("))
        self.assertIn("if (!s_pal_row_img) return;", func("static void pal_row_bake(void)"))   # the face picture
        self.assertIn("if (s_vol_val)", NAV[NAV.index("void nav_volume_changed(void)"):][:300])
        self.assertIn("if (pl->fill)", func("static void pill_show(pill_t *pl)"))
        self.assertIn("if (s_settings) lv_obj_set_style_translate_x(s_settings", func("static void hlab_slide_exec("))
        self.assertIn("return s_settings && s_panel == s_settings", func("bool nav_voice_page_on_top(void)"))
        self.assertIn('"Settings", settings_build, settings_up, .tick = settings_tick, .freed = settings_freed }', NAV)


if __name__ == "__main__":
    unittest.main()


class NoPanelIsNotSettings(unittest.TestCase):
    """28 Dec: first boot panicked in settings_tick: s_panel (no panel) == s_settings (not built yet), both NULL."""

    def test_every_settings_compare_needs_it_built(self):
        import re
        from pathlib import Path
        src = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "nav.c").read_text()
        for m in re.finditer(r"s_panel\s*==\s*s_settings", src):
            line = src[src.rfind("\n", 0, m.start()) + 1: src.find("\n", m.end())]
            self.assertIn("s_settings &&", line, line.strip())
        self.assertIn('"Settings", settings_build, settings_up, .tick = settings_tick, .freed = settings_freed }', src)
