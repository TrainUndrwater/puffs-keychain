"""Haptics: one cheap check per feature or fix the owner asked for (owner, 16 Dec 7:03 PM: "every new
light feature gets a small test to ensure that it made it into some larger branch"). Each fails if a
merge or another thread's work drops that change. Deeper tests live in test_haptic.py and
test_silent_bell.py. Add a line with every new Haptics feature, in the same commit."""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
ROOT = FW.parents[1]
NAV = (FW / "nav.c").read_text()
LAB = (FW / "haptic_lab.c").read_text()
LOGIC = (FW / "haptic_lab_logic.c").read_text()
HAP = (FW / "haptic.c").read_text()
HAP_H = (FW / "haptic_logic.h").read_text()
AVATAR = (FW / "avatar.c").read_text()


def has(test, src, *needles):
    for n in needles:
        test.assertIn(n, src, n)


class HapticFeatures(unittest.TestCase):
    def test_opens_from_settings_not_the_drawer(self):   # owner, 21 Dec 12:53 PM: Haptics left the drawer for Settings
        self.assertNotIn("TILE_HAPTICS", NAV)
        has(self, NAV, 'r = m_row(pg, LV_SYMBOL_BARS, "Haptics", NULL);', "haptics_row_cb, LV_EVENT_CLICKED",
            "static void haptics_row_cb(lv_event_t *e) { (void)e; hlab_open_from_settings(); }")

    def test_back_chevron_and_slides(self):   # chevron back; 6:27 PM slide 250 ms both ways
        has(self, LAB, "#define SLIDE_MS   250", "LV_DIR_RIGHT) hlab_back();", "show_dir(PG_FEEL, 1);")
        has(self, NAV, "void nav_hlab_to_settings(void)", "#define HLAB_SLIDE_MS 250", "lv_anim_set_duration(&a, HLAB_SLIDE_MS);")

    def test_dots_and_pills(self):   # 6:26 PM: Morse-style glyphs
        has(self, LOGIC, "int hl_dots(")
        has(self, LAB, "&HL_DOTS_CARD", "&HL_DOTS_BIG")

    def test_edit_update_and_reset(self):
        has(self, LAB, '"Reset", edit_save_cb', '"Update", edit_save_cb', "haptic_lab_set_tune(s_item, reset ? NULL : &s_edit);")

    def test_silent_switch_preset_drives_the_toggle(self):   # crisp by default
        has(self, LOGIC, '{ "Silent on", "Like an iPhone\'s ring switch", true, 3, { { 127, 25 }, { 0, 70 }, { 127, 25 } } },')
        has(self, HAP, "haptic_lab_seq(HL_SILENT, &q);")

    def test_bell_with_slash(self):   # 6:17 PM; bolder + 4 px left 6:23 PM; rings once; home static
        has(self, (ROOT / "tools" / "make_bell_icon.py").read_text(), "2.66 * u")
        has(self, NAV, '#include "bell_anim.h"', "lv_obj_align(s_incog_icon, LV_ALIGN_LEFT_MID, 18, 0);")
        has(self, AVATAR, "lv_image_set_src(s_batt_incog, &icon_bell_slash_20);")
        self.assertFalse((FW / "icon_incognito.c").exists())

    def test_rapid_stop_and_tracking(self):   # 6:35 PM
        has(self, HAP_H, "#define DA_TOP_CFG1_VAL  0x18", "#define DA_CFG1_RAPID_STOP 0x02")
        has(self, HAP, "reverse = true;", "uint8_t cfg = wide ? (base & ~(DA_CFG1_TRACKING | DA_CFG1_ACCEL)) : base;")   # 17 Dec 11:31 AM: our 6 ms reverse pulse
        self.assertNotIn("| DA_CFG1_RAPID_STOP", HAP)

    def test_click_and_tap(self):
        has(self, LOGIC, '{ HL_CLICK, "A light tap", true, 1, { { HL_CLICK_LV, HL_CLICK_MS } } }')   # 7:46 PM: lighter
        has(self, (FW / "haptic_lab_logic.h").read_text(), "#define HL_CLICK_MS      4")   # 7:37 PM: 30 % shorter

    def test_preset_cleanup(self):   # 7:25 PM: Tap, Double tap, Failure, Retry gone; Start click click; Error
        for gone in ('"Tap"', '"Double tap"', '"Failure"', '"Retry"', '"Notification"'):
            self.assertNotIn(gone, LOGIC)
        has(self, LOGIC, '{ "Start", "Click, click", true, 3,', '{ "Error", "Something went wrong",',
            '{ "Success", "Rising da-DUM", false, 3, { { 70, 25 }, { 0, 60 }, { 127, 35 } } }')
        has(self, HAP, '"hl_tune3"', "tune_from_old(")
        has(self, (FW / "ui_micro.c").read_text(), 'haptic_play_seq(&q, "micro");')   # no speaker tick off-app

    def test_page_rebuilds_after_the_tap(self):   # 6:36 PM crash fix
        has(self, LAB, "lv_async_call(show_async, NULL);")

    def test_chip_features(self):   # 6:39 and 7:01 PM
        has(self, LAB, "case PG_SET: build_settings(s_page[page]); break;", '"Resonance"', '"Steady strength"', '"Play from chip memory"',
            '"Frequency tracking"', "sharp_slider(pg, &s_tmp[2], edit_changed);", "sharp_slider(pg, &s_tmp[4], make_changed);")
        has(self, HAP, 'nvs_set_u16(n, "lra_per2"', "wm_load();", 'nvs_set_u8(n, "hl_chip2"')

    def test_kick_start_on_by_default(self):   # 7:09 PM: overdrive, inside the rating
        has(self, (FW / "haptic.h").read_text(),
            "#define HAPTIC_CHIP_DEFAULT (HAPTIC_CHIP_TRACKING | HAPTIC_CHIP_KICK | HAPTIC_CHIP_CLICK)")
        has(self, HAP, "c |= DA_CFG1_ACCEL;", "kick start held at ABSMAX")
        has(self, LAB, '"Kick start"')

    def test_smooth_drive(self):
        has(self, HAP, "wr(DA_SEQ_CTL1, on ? (s_seq_ctl1 | 0x02) : s_seq_ctl1);", "if (sm) smooth(true);")
        has(self, LAB, '"Smooth drive"')

    def test_standby_between_buzzes(self):
        has(self, HAP, "wr(DA_TOP_CTL1, DA_MODE_INACTIVE | DA_STANDBY_EN);", "DA_MODE_DRO | DA_STANDBY_EN")

    def test_supply_and_impedance_readouts(self):
        has(self, HAP, "o->vdd_mv = s_vdd_mv;", "da_vdd_mv(rd(DA_ADC_VDD_H), rd(DA_ADC_VDD_L))", "o->imp_mohm =")
        has(self, (FW / "test.c").read_text(), '\\"vdd_mv\\":%d')
        has(self, LAB, "h.vdd_mv / 1000")
        has(self, (FW / "sync.c").read_text(), 'reply[512];')   # the longer "haptic info" fits (7:20 PM)

    def test_click_sound(self):   # 7:09 PM: a tiny tick with Click, never in Silent or over a sound
        audio = (FW / "audio.c").read_text()
        has(self, audio, "static int click_render(", "bool audio_click(void)",
            "if (!s_spk || audio_incognito() || s_spk_held || !s_chime_q) return false;")
        has(self, HAP, '!strcmp(name, HL_CLICK)) && (s_chip & HAPTIC_CHIP_CLICK) && audio_click_at(tap)')
        has(self, LAB, '"Click sound"')
        has(self, audio, "#define CLICK_LEAD_MS 250", "buf[lead + i] = (int16_t)(f[i] / peak * CLICK_PEAK * gain * 32767);", "void audio_click_warm(void)")   # 7:22/7:37 PM: audible
        has(self, LAB, "void hlab_shown(void) { audio_click_warm();")

    def test_sonos_volume_clicks(self):   # 17 Dec 1:04 PM: a click per 1 %, no Music up / down on release
        m = (FW / "music.c").read_text()
        has(self, m, "ui_detent_begin(&s_vdet, v_now, 0, 100);", "ui_detent_move(&s_vdet, v, 0, 100);", "ui_detent_end();")
        self.assertNotIn("HL_UP", m)
        self.assertNotIn("HL_DOWN", m)

    def test_long_and_silent_three_gone(self):   # owner, 16 Dec 8:17 PM (the 8:57 PM rollback had brought them back)
        self.assertNotIn('"Silent, three"', LOGIC)
        self.assertNotIn('{ "Long",', LOGIC)
        h = (FW / "haptic.c").read_text()
        self.assertIn('nvs_get_blob(h, "hl_tune5"', h)
        self.assertIn('tune_from(ORDER4,', h)   # saved tunes carried to their presets by name

    def test_pals_wheel_ticks(self):   # 8:04 PM: a pals swipe ticks three Clicks, slowing like a prize wheel
        nav = (FW / "nav.c").read_text()
        has(self, nav, "if (!s_pal_cmd && !ui_micro_tap_quiet()) ui_micro_ticks(1);   // one Click as the new pal lands", "audio_click_warm();   // the ticks after a swipe")
        has(self, (FW / "ui_micro.c").read_text(), "void ui_micro_ticks(int n)", 'haptic_click(HL_CLICK, true);')

    def test_renamed(self):   # 9:03 PM: names only, no sections
        has(self, (FW / "haptic_lab_logic.h").read_text(), '#define HL_CLICK "UI (every tap)"')
        has(self, LOGIC, '{ "Silent on", ')

    def test_tap_click_back(self):   # 9:03 PM: every control tap clicks again, safely
        has(self, HAP, "#define LAB_SLOTS 6", "a tap never waits for the speaker")
        has(self, (FW / "ui_micro.c").read_text(), "haptic_tap_ok(haptic_busy(), now, s_tap_at)", 'haptic_click("tap", true);')
        has(self, (FW / "audio.c").read_text(), "click_render(&s_chime_buf[CHIME_TAP], 0.5f);")

    def test_haptics_rows_not_cut_by_tap_click(self):   # 9:56 PM: the panel is never the active screen
        has(self, LAB, "bool hlab_showing(void) { return s_panel && lv_obj_is_visible(s_panel); }")
        self.assertNotIn("lv_screen_active() == s_panel", LAB)
        has(self, (FW / "ui_micro.c").read_text(), "never over another buzz")

    def test_purr_deeper_click_stronger_fast_up(self):   # 10:03 PM
        has(self, (FW / "haptic_lab_logic.h").read_text(), "#define HL_CLICK_LV      104")
        has(self, LOGIC, "fade to swell, 43 -> 127")

    def test_silent_text_right(self):   # 10:06 PM: bell left, Silent right
        has(self, (FW / "nav.c").read_text(), "lv_obj_align(s_incog_label, LV_ALIGN_RIGHT_MID, -22, 0);")

    def test_purr_on_off(self):   # 10:09 PM
        has(self, LOGIC, '{ "Purr on", "Faint, swelling to full", false, 30,', '{ "Purr off", "Full, fading to faint", false, 30,', '{ "Purr, quick", "Low, then a late swell", false, 15,')
        has(self, LAB, "item = i == on + 1 ? off : i - 1;")

    def test_click_volume_setting(self):   # 10:15 PM: a Click volume slider; gain, not smaller samples
        has(self, LAB, 'slider(pg, "Click volume", &s_click_vol_ui, 0, 100, " %", click_vol_changed);', "s->done = click_vol_done;", "if (s->done) s->done();", "click_vol_slider(pg);")
        has(self, (FW / "audio.c").read_text(), "chime_play_gain(buf, n, audio_click_gain(audio_click_volume()))", '"click_vol"')

    def test_tap_click_everywhere(self):   # 10:21 PM: switcher, settings, approvals, to-dos
        has(self, (FW / "ui_micro.c").read_text(), "lv_indev_add_event_cb(in, tap_any_cb, LV_EVENT_CLICKED, NULL);",
            "lv_obj_get_width(o) >= 440 || lv_obj_get_event_count(o) == 0")
        has(self, (FW / "nav.c").read_text(), "ui_micro_tap_everywhere();")

    def test_haptics_full_height(self):   # 17 Dec 11:29 AM: no black band at the bottom
        has(self, LAB, "lv_obj_set_size(s_scroll, 466, 466);")   # 20 Dec: no close strip (NoBottomEdgeClose)

    def test_sliders_let_the_page_scroll(self):   # 17 Dec 11:31 AM
        has(self, LAB, "mode = d > 0 ? 1 : 2;", "if (code == LV_EVENT_PRESSED) { p0 = p; mode = s->vol && drag_from_top(p.y) ? 2 : 0; s->start = *s->v; if (!s->quiet) ui_detent_begin(&s->det, *s->v, s->min, s->max); return; }")
        self.assertNotIn("if (code == LV_EVENT_PRESSED) lv_obj_remove_flag(s_scroll, LV_OBJ_FLAG_SCROLLABLE);", LAB)

    def test_sliders_skinnier(self):   # 17 Dec 11:35 AM: room either side to drag
        has(self, LAB, "#define SLIDER_W   300", "lv_obj_set_ext_click_area(s->track, 6);")

    def test_off_resonance_brake_in_step(self):   # 17 Dec 11:35 AM: 184 Hz + crisp still long
        has(self, HAP, "if (i && q->s[i].level < 0 && !sm) {", "base & ~(DA_CFG1_TRACKING | DA_CFG1_ACCEL)")

    def test_volumes_never_buzz(self):   # 17 Dec 11:38 AM
        has(self, LAB, "static void click_vol_done(void) { audio_click_at(false); }")
        has(self, NAV, "ui_press_own_haptic(pl->track);")

    def test_resonance_static_once_saved(self):   # 17 Dec 11:39 AM
        has(self, HAP, "else if (track && !s_res_saved) res_measure(false);")

    def test_every_buzz_logged(self):   # 17 Dec 11:53 AM
        has(self, HAP, '(haptic_quick(name) ? haptic_log_serial : storage_event)("haptic: %s steps %d/%d want %d ms took %d ms cfg 0x%02x sharp %d kick %d wm %d res %d Hz str %d ev 0x%02x",')   # taps and detents: serial only (1:03 PM)

    def test_clicks_keep_kick(self):   # 17 Dec 12:39 PM: without the kick taps were all over the place
        self.assertNotIn("if (drive_ms <= 20) cfg &= ~DA_CFG1_ACCEL;", HAP)


if __name__ == "__main__":
    unittest.main()


class HapticsHomeAndVolumeFeel(unittest.TestCase):
    """Owner, 17 Dec 9:52 AM ("build it", mock-up v3): Haptics opens on a home of Strength and Click
    volume, then Taps (today's cards under group headers, tap plays, hold tunes) and Settings (every chip
    switch and the motor readings). Plus the Volume feel experiment: three practice sliders A/B/C."""
    @classmethod
    def setUpClass(cls):
        import ctypes, subprocess, tempfile
        so = Path(tempfile.mkdtemp()) / "lab.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "haptic_lab_logic.c"),
                        str(FW / "haptic_logic.c")], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.src = (FW / "haptic_lab.c").read_text()

    def test_home(self):
        has(self, self.src, "enum { PG_HOME, PG_LIB, PG_FEEL, PG_EDIT, PG_MAKE, PG_SET, PG_EXP, PG_PAD, PG_XEDIT, PG_ADV, PG_N };",
            'void hlab_shown(void) { audio_click_warm(); show(PG_HOME); }', 'title(pg, "Haptics");',
            'slider(pg, "Strength", &s_strength_ui, 0, 100, " %", NULL)->done = strength_done;', "click_vol_slider(pg);",
            'nav_card(pg, "Taps", sub, PG_LIB);', 'nav_card(pg, "Settings", sub, PG_SET);')
        home = self.src.split("static void build_home(lv_obj_t *pg)")[1].split("\n}\n")[0]
        self.assertNotIn("chip_card", home)

    def test_taps_keep_tap_and_hold(self):
        lib = self.src.split("static void build_library(lv_obj_t *pg)")[1].split("\n}\n")[0]
        has(self, lib, 'title(pg, "Taps");', "LV_EVENT_SHORT_CLICKED", "LV_EVENT_LONG_PRESSED", "HL_GROUP_NAME[g]", '"Make your own"')
        self.assertNotIn("chip_section", lib)

    def test_groups(self):
        import ctypes
        self.L.hl_group.argtypes = [ctypes.c_char_p]
        g = {n: self.L.hl_group(n.encode()) for n in ("UI (every tap)", "Start", "Stop", "Silent on",
             "Success", "Error", "Heartbeat", "Purr on", "Purr off", "Purr, quick")}
        self.assertEqual(sorted(set(g.values())), [0, 1, 3, 4])   # no Music group (17 Dec 1:04 PM)
        self.assertEqual(g["Purr off"], g["Purr on"])

    def test_settings(self):
        st = self.src.split("static void build_settings(lv_obj_t *pg)")[1].split("\n}\n")[0]
        for n in ("Steady strength", "Play from chip memory", "Frequency tracking", "Kick start", "Smooth drive", "Click sound"):
            self.assertIn(f'chip_card(pg, "{n}"', st)
        has(self, st, 's_res_card = card(pg, "Resonance", "");')
        self.assertNotIn('"Volume feel"', self.src)

    def test_ramp_table(self):
        self.assertEqual([self.L.hl_ramp_level(k) for k in range(1, 13)],
                         [13, 25, 38, 51, 64, 76, 89, 102, 114, 127, 127, 127])
        self.assertEqual(self.L.hl_ramp_level(0), 13)

    def test_volume_feel_gone(self):   # 17 Dec 1:04 PM: B is every slider now
        for gone in ("build_volume", "PG_VOL", "vol_a_done", "s_vol["):
            self.assertNotIn(gone, self.src)
