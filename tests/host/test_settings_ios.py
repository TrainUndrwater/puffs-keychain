"""Settings in iOS style (owner, 17 Dec 10:54 AM, from the mock-up): grouped cards with section
headers, coloured icon tiles, green switches, the sliders inside their card; same rows as before."""
import os, re, unittest

NAV = os.path.join(os.path.dirname(__file__), '..', '..', 'firmware', 'main', 'nav.c')


class SettingsIosStyle(unittest.TestCase):
    def setUp(self):
        self.s = open(NAV).read()

    def test_groups_and_headers(self):
        s = self.s
        self.assertIn('static lv_obj_t *m_group(lv_obj_t *pg, const char *header)', s)
        for h in ('HOME SCREEN', 'RECORDING', 'ABOUT'):   # 21 Dec 12:53 PM: DISPLAY, SPEAKER, VOICE, STATUS went; UI at 7:13 PM (Classic gone)
            self.assertIn(f'm_group(pg, "{h}");', s)
        self.assertIn('if (!s_m_grp) m_group(pg, NULL);', s)

    def test_tiles_switches_sliders(self):
        s = self.s
        self.assertIn('lv_obj_set_size(t, s_m_round ? M_TILE_ROUND : M_TILE, s_m_round ? M_TILE_ROUND : M_TILE);', s)
        self.assertIn('lv_obj_set_style_radius(t, s_m_round ? LV_RADIUS_CIRCLE : 9, 0);', s)   # home's: round 40 px
        self.assertIn('static uint32_t m_tile_color(const char *sym)', s)
        self.assertIn('lv_color_hex(0x34C759), LV_PART_INDICATOR | LV_STATE_CHECKED', s)
        self.assertIn('lv_obj_create(s_m_grp ? s_m_grp : pg);   // in its row\'s card', s)

    def test_cheap_to_scroll(self):
        body = self.s[self.s.index('static lv_obj_t *m_group('):self.s.index('static void m_show(int page)\n{')]
        for bad in ('shadow', 'clip_corner', 'bg_grad', 'LV_OPA_50', 'set_style_opa('):
            self.assertNotIn(bad, body)

    def test_rows_unchanged(self):
        s = self.s
        for name in ('"General"', '"Display"', '"AI"', '"Sound & voice"', '"Haptics"', '"Wi-Fi"', '"Mac"', '"Version"', '"Card"',
                     '"Brightness"', '"Dark mode"', '"Volume"', '"Boost"', '"Chime"', '"Voice"',
                     '"Wake word"', '"Always on"'):
            self.assertIn(name, s)
        self.assertIn('ui_page_follow_back(s_set_scroll, &s_m_back);', s)
        self.assertIn('settings:sound', s)

    def test_hidden_pages_parked(self):
        # speed pass (17 Dec): pages not shown sit outside the scroll, so a scroll moves one page
        s = self.s
        self.assertIn('static lv_obj_t *s_set_park;', s)
        self.assertIn('lv_obj_set_parent(s_mpage[k], s_set_park);', s)
        self.assertIn('lv_obj_set_parent(s_mpage[k], s_set_scroll);', s)


class BatteryPage(unittest.TestCase):
    """Settings > Battery (owner, 17 Dec 11:12 AM): readings made off the screen's task, only while Settings is open."""
    def test_page_and_reader(self):
        s = open(NAV).read()
        p = open(os.path.join(os.path.dirname(NAV), 'power.cpp')).read()
        self.assertIn('MP_BATT, MP_VOICE, MP_COUNT', s)   # Voice got its own page, 19 Dec
        self.assertIn('r = m_link(pg, LV_SYMBOL_BATTERY_FULL, "Battery", MP_BATT);', s)
        for t in ('"Voltage"', '"Charging stops at"', '"USB power"', '"Limit we set, not measured"', '"Charger chip"',
                  '"The battery has no thermometer"'):
            self.assertIn(t, s)
        tick = s[s.index('static void settings_tick(void)'):]
        tick = tick[:tick.index('\n}\n')]
        self.assertNotIn('power_read()', tick)          # no I2C on the LVGL task
        self.assertIn('power_detail_watch();', tick)
        self.assertIn('s_det_want_until = esp_timer_get_time() + 3000000;', p)   # stops when Settings closes
        self.assertIn('ulTaskNotifyTake(pdTRUE, portMAX_DELAY);', p)
        self.assertIn('s_pmu.enableTemperatureMeasure();', p)


class VoicePage(unittest.TestCase):
    """Settings > Sound & voice > Voice is its own page (owner, 19 Dec 7:50 AM), and back goes to Sound."""

    def test_row_opens_the_page_and_back_is_sound(self):
        s = open(NAV).read()
        cb = s[s.index("static void voice_cb(lv_event_t *e)"):]
        cb = cb[:cb.index("\n}\n")]
        self.assertIn("m_show_voice();", cb)
        self.assertIn("static void m_show_voice(void) { m_show(MP_VOICE); }", s)
        self.assertIn("if (s_mp_cur == MP_CHIME || s_mp_cur == MP_VOICE) return MP_SOUND;", s)

    def test_old_switch_key_is_never_read(self):
        v = open(os.path.join(os.path.dirname(NAV), "voices.c")).read()
        self.assertNotIn("chatrep2", v)   # a saved value from the old switch just sits unused in NVS
        self.assertEqual(set(re.findall(r'nvs_[gs]et_\w+\([mn], "(\w+)"', v)), {"gptvoice", "gptmoved"})   # the GPT switch is all it keeps


def part(s, head):
    f = s[s.index(head):]
    return f[:f.index("\n}\n")]


class Redesign21Dec(unittest.TestCase):
    """Owner, 21 Dec 12:53 PM (approved design, then the battery bar): the character card with a battery bar,
    Display, AI, Sound & voice, Haptics | General; AI above Sound & voice; General holds Wi-Fi, Mac, Battery
    and ABOUT (Version, Card); Battery opens from General and the bar and goes back to its opener."""

    def setUp(self):
        self.s = open(NAV).read()
        self.home = self.s[self.s.index("lv_obj_t *pg = s_mpage[MP_HOME] = m_page();"):self.s.index("pg = s_mpage[MP_GENERAL] = m_page();")]
        self.gen = self.s[self.s.index("pg = s_mpage[MP_GENERAL] = m_page();"):self.s.index("// DISPLAY (was Appearance)")]

    def test_home_order_ai_before_sound(self):
        h = self.home
        at = [h.index(k) for k in ("pal_card_build(pg);", '"Display", MP_LOOK', '"AI", MP_AI', '"Sound & voice", MP_SOUND',
                                   '"Haptics"', '"General", MP_GENERAL')]
        self.assertEqual(at, sorted(at))
        self.assertIn('s_ai_val = m_value(r, voices_gpt() ? "OpenAI" : "Anthropic", false);', h)

    def test_battery_is_under_general_not_home(self):
        self.assertNotIn('"Battery", MP_BATT', self.home)
        self.assertIn('r = m_link(pg, LV_SYMBOL_BATTERY_FULL, "Battery", MP_BATT);', self.gen)

    def test_general_holds_wifi_mac_version_card(self):
        g = self.gen
        at = [g.index(k) for k in ('"Wi-Fi"', '"Mac"', '"Battery"', 'm_group(pg, "ABOUT");', '"Version"', '"Card"')]
        self.assertEqual(at, sorted(at))
        self.assertIn("esp_app_get_description()->version", g)
        for gone in ('"Connectivity"', '"Device"', '"Appearance"', "MP_CONN", "MP_DEVICE", "s_set_val["):
            self.assertNotIn(gone, self.s)
        tick = part(self.s, "static void settings_tick(void)")   # the moved labels still follow
        for n in ("set_if_changed(s_set_macval, mac);", "set_if_changed(s_set_wifiname, wifi);", 'set_if_changed(s_set_card, "No card");'):
            self.assertIn(n, tick)

    def test_back_from_battery_goes_to_its_opener(self):
        s = self.s
        self.assertIn("if (page == MP_BATT) s_bat_from = s_mp_cur;", part(s, "static void m_open_cb(lv_event_t *e)"))
        par = part(s, "static int m_parent(void)")
        self.assertIn("if (s_mp_cur == MP_BATT) return s_bat_from;", par)
        self.assertIn("return MP_HOME;", par)
        self.assertIn("m_show(m_parent());", part(s, "static void m_gesture_cb(lv_event_t *e)"))   # swipe back too
        self.assertIn("lv_obj_t *pg = s_mpage[m_parent()];", part(s, "static lv_obj_t *m_under(void)"))

    def test_character_card(self):
        c = part(self.s, "static void pal_card_build(lv_obj_t *pg)")
        self.assertIn("lv_obj_set_style_radius(g, 34, 0);", c)
        self.assertIn("#define PAL_CARD_TOP 100", self.s)   # 104 pushed the Display row under the close strip (photo, 21 Dec)
        self.assertIn("#define PAL_CARD_BAT 52", self.s)
        self.assertIn("#define PAL_ROW_PIC 84", self.s)
        for n in ('"Change character"', "pal_card_cb, LV_EVENT_CLICKED", "&inter_semibold_27", "LV_SYMBOL_RIGHT",
                  '"Battery"', "(void *)(intptr_t)MP_BATT", "BB_H / 2, 0x3A3A3C", "&inter_semibold_22", "LV_SYMBOL_CHARGE"):
            self.assertIn(n, c)
        self.assertIn("tile_open(TILE_PALS);", part(self.s, "static void pal_card_cb(lv_event_t *e)"))

    def test_bar_changes_only_on_a_change(self):
        b = part(self.s, "static void bat_bar_show(const power_detail_t *d)")
        self.assertIn("if (pct == s_bb_pct && chg == s_bb_chg) return;", b)
        self.assertLess(b.index("if (pct == s_bb_pct && chg == s_bb_chg) return;"), b.index("lv_obj_"))
        self.assertIn("ui_status_batt(pct, chg).low", b)   # the firmware's own low threshold, not a new number
        self.assertNotIn("power_read", b)
        self.assertIn('"--"', b)
        for c in ("#define BB_GREEN     0x30D158", "#define BB_RED       0xFF453A", "#define BB_RED_TEXT  0xFF6961"):
            self.assertIn(c, self.s)
        self.assertIn("bat_bar_show(d);", part(self.s, "static void battery_page_show(const power_detail_t *d)"))   # the same reading

    def test_picture_baked_outside_the_draw_path(self):
        s = self.s
        bake = part(s, "static void pal_row_bake(void)")
        self.assertIn("heap_caps_malloc(T * T * 3, MALLOC_CAP_SPIRAM)", bake)
        self.assertIn("heap_caps_free(s_pal_row_px);", bake)   # the old pal's picture goes
        self.assertIn("pal_head_bake(", bake)                  # the head found by one rule (pals_logic.c)
        self.assertLess(bake.index("pal_head_bake("), bake.index("heap_caps_free(scratch);"))   # its scratch freed at once
        self.assertIn("if (s_pal_row_px && !strcmp(s_pal_row_for, sprites_face())) return;", bake)   # once per pal
        self.assertIn("lv_timer_create(pal_row_bake_cb, PAL_ROW_BAKE_MS, NULL)", part(s, "static void pal_pick_home(lv_timer_t *t)"))
        self.assertIn("lv_timer_create(pal_row_bake_cb, PAL_ROW_BAKE_MS, NULL)", part(s, "static void tile_open(int which)\n{"))   # no warm: at the open
        # never from an event or draw callback
        for m in __import__("re").finditer(r"static void (\w+)\(lv_event_t \*e\)\n\{", s):
            self.assertNotIn("pal_row_bake", part(s, m.group(0)), m.group(1))
        self.assertNotIn("apps_tile_refresh", s)

    def test_choices_and_check_rows(self):
        s = self.s
        self.assertIn("static lv_obj_t *m_choice(lv_obj_t *pg, const char *a, const char *b, int on, lv_event_cb_t cb, int aw)", s)
        self.assertIn("box(c, (i ? M_CHOICE_W - aw : aw) - 4, M_CHOICE_H - 8, 11, 0x626267);", s)
        disp = s[s.index("// DISPLAY (was Appearance)"):s.index("// AI: the one main switch")]
        self.assertLess(disp.index('"Brightness"'), disp.index('"Dark mode"'))
        self.assertNotIn("m_group(", disp[:disp.index('"Dark mode"')])   # one card for both

    def test_remote_show_commands(self):
        show = part(self.s, "static bool show_do(const char *what)")
        self.assertIn('else if (!strcmp(what, "settings:sound")) { tile_open(TILE_SETTINGS); m_show_sound(); }', show)
        self.assertIn("m_show(MP_SOUND);", show)
        self.assertNotIn("m_show(3", show)
        self.assertIn("hlab_open_panel();", show)
        self.assertNotIn("TILE_HAPTICS", show)


if __name__ == '__main__':
    unittest.main()
