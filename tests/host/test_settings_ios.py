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
        for h in ('DISPLAY', 'SPEAKER', 'VOICE', 'RECORDING', 'STATUS'):
            self.assertIn(f'm_group(pg, "{h}");', s)
        self.assertIn('if (!s_m_grp) m_group(pg, NULL);', s)

    def test_tiles_switches_sliders(self):
        s = self.s
        self.assertIn('lv_obj_set_size(t, M_TILE, M_TILE);', s)
        self.assertIn('static uint32_t m_tile_color(const char *sym)', s)
        self.assertIn('lv_color_hex(0x34C759), LV_PART_INDICATOR | LV_STATE_CHECKED', s)
        self.assertIn('lv_obj_create(s_m_grp ? s_m_grp : pg);   // in its row\'s card', s)

    def test_cheap_to_scroll(self):
        body = self.s[self.s.index('static lv_obj_t *m_group('):self.s.index('static void m_show(int page)\n{')]
        for bad in ('shadow', 'clip_corner', 'bg_grad', 'LV_OPA_50', 'set_style_opa('):
            self.assertNotIn(bad, body)

    def test_rows_unchanged(self):
        s = self.s
        for name in ('"Connectivity"', '"Appearance"', '"Sound & voice"', '"Device"', '"Wi-Fi"', '"Mac"',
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


if __name__ == '__main__':
    unittest.main()


class BatteryPage(unittest.TestCase):
    """Settings > Battery (owner, 17 Dec 11:12 AM): readings made off the screen's task, only while Settings is open."""
    def test_page_and_reader(self):
        s = open(NAV).read()
        p = open(os.path.join(os.path.dirname(NAV), 'power.cpp')).read()
        self.assertIn('MP_BATT, MP_VOICE, MP_COUNT', s)   # Voice got its own page, 19 Dec
        self.assertIn('m_link(pg, LV_SYMBOL_BATTERY_FULL, "Battery", MP_BATT);', s)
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
        self.assertIn("s_mp_cur == MP_CHIME || s_mp_cur == MP_VOICE ? MP_SOUND : MP_HOME", s)

    def test_old_switch_key_is_never_read(self):
        v = open(os.path.join(os.path.dirname(NAV), "voices.c")).read()
        self.assertNotIn("chatrep2", v)   # a saved value from the old switch just sits unused in NVS
        self.assertEqual(set(re.findall(r'nvs_[gs]et_\w+\([mn], "(\w+)"', v)), {"gptvoice", "gptmoved"})   # the GPT switch is all it keeps
