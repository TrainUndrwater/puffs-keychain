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
    def test_app_in_drawer_top_right_with_lab_tag(self):   # 16 Dec, swapped with Settings 6:23 PM
        has(self, NAV, "icon_tile(TILE_HAPTICS, APPS_COL(2), APPS_ROW(0) + APPS_GRID_Y",
            "icon_tile(TILE_SETTINGS, APPS_COL(2), APPS_ROW(1) + APPS_GRID_Y", '"LAB"')

    def test_back_chevron_and_slides(self):   # chevron back; 6:27 PM slide 250 ms both ways
        has(self, LAB, "#define SLIDE_MS   250", "LV_DIR_RIGHT) hlab_back();", "show_dir(PG_FEEL, 1);")
        has(self, NAV, "void nav_hlab_to_drawer(void)", "lv_anim_set_duration(&a, 250);")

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
        has(self, HAP, "crisp && track ? (base | DA_CFG1_RAPID_STOP)")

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
        has(self, LAB, "chip_section(pg);", '"Resonance"', '"Steady strength"', '"Play from chip memory"',
            '"Frequency tracking"', "sharp_slider(pg, &s_tmp[2], edit_changed);", "sharp_slider(pg, &s_tmp[4], make_changed);")
        has(self, HAP, 'nvs_set_u16(n, "lra_per"', "wm_load();", 'nvs_set_u8(n, "hl_chip"')

    def test_kick_start_on_by_default(self):   # 7:09 PM: overdrive, inside the rating
        has(self, (FW / "haptic.h").read_text(),
            "#define HAPTIC_CHIP_DEFAULT (HAPTIC_CHIP_MEMORY | HAPTIC_CHIP_TRACKING | HAPTIC_CHIP_KICK | HAPTIC_CHIP_CLICK)")
        has(self, HAP, "c |= DA_CFG1_ACCEL;", "s_no_kick[s_no_kick_n++] = hash;")
        has(self, LAB, '"Kick start"')

    def test_smooth_drive(self):
        has(self, HAP, "wr(DA_SEQ_CTL1, on ? (s_seq_ctl1 | 0x02) : s_seq_ctl1);", "if (sm) smooth(true);")
        has(self, LAB, '"Smooth drive"')

    def test_standby_between_buzzes(self):
        has(self, HAP, "wr(DA_TOP_CTL1, DA_MODE_INACTIVE | DA_STANDBY_EN);", "DA_MODE_DRO | DA_STANDBY_EN")

    def test_supply_and_impedance_readouts(self):
        has(self, HAP, "o->vdd_mv = s_vdd_mv;", "s_vdd_mv = (int)((rd(DA_ADC_VDD_H)", "o->imp_mohm =")
        has(self, (FW / "test.c").read_text(), '\\"vdd_mv\\":%d')
        has(self, LAB, "h.vdd_mv / 1000")
        has(self, (FW / "sync.c").read_text(), 'reply[512];')   # the longer "haptic info" fits (7:20 PM)

    def test_click_sound(self):   # 7:09 PM: a tiny tick with Click, never in Silent or over a sound
        audio = (FW / "audio.c").read_text()
        has(self, audio, "static int click_render(", "bool audio_click(void)",
            "if (!s_spk || audio_incognito() || s_spk_held || !s_chime_q) return false;")
        has(self, HAP, '!strcmp(name, HL_CLICK)) && (s_chip & HAPTIC_CHIP_CLICK) && audio_click_at(tap)')
        has(self, LAB, '"Click sound"')
        has(self, audio, "#define CLICK_LEAD_MS 250", "wood * env * 0.35f * gain * 32767);   // clack", "void audio_click_warm(void)")   # 7:22/7:37 PM: audible
        has(self, LAB, "void hlab_shown(void) { audio_click_warm();")

    def test_sonos_volume_up_down(self):   # 7:39 PM: Up as the volume goes up, Down as it goes down
        has(self, (FW / "music.c").read_text(),
            'if (v_now != v_begin) ui_micro_buzz(v_now > v_begin ? HL_UP : HL_DOWN, false);')

    def test_silent_three(self):   # 7:40 PM: experimental Silent response, last so saved tunes keep their place
        has(self, LOGIC, '{ "Silent, three", "Three short, clean buzzes", true, 5,',
            '{ { 127, 12 }, { 0, 45 }, { 127, 12 }, { 0, 45 }, { 127, 12 } } },   // 7:46 PM: more staccato')

    def test_pals_wheel_ticks(self):   # 8:04 PM: a pals swipe ticks three Clicks, slowing like a prize wheel
        nav = (FW / "nav.c").read_text()
        has(self, nav, "ui_micro_ticks(1);   // one Click as the new pal lands", "audio_click_warm();   // the ticks after a swipe")
        has(self, (FW / "ui_micro.c").read_text(), "void ui_micro_ticks(int n)", 'haptic_play_seq(&q, HL_CLICK);')

    def test_renamed(self):   # 9:03 PM: names only, no sections
        has(self, (FW / "haptic_lab_logic.h").read_text(), '#define HL_CLICK "UI (every tap)"', '#define HL_UP    "Music up"',
            '#define HL_DOWN  "Music down"')
        has(self, LOGIC, '{ "Silent on", ')

    def test_tap_click_back(self):   # 9:03 PM: every control tap clicks again, safely
        has(self, HAP, "#define LAB_SLOTS 6", "a tap never waits for the speaker")
        has(self, (FW / "ui_micro.c").read_text(), "haptic_tap_ok(hlab_showing(), haptic_busy(), now, s_tap_at)", 'haptic_play_seq(&q, "tap");')
        has(self, (FW / "audio.c").read_text(), "click_render(&s_chime_buf[CHIME_TAP], 0.5f);")

    def test_haptics_rows_not_cut_by_tap_click(self):   # 9:56 PM: the panel is never the active screen
        has(self, LAB, "bool hlab_showing(void) { return s_panel && lv_obj_is_visible(s_panel); }")
        self.assertNotIn("lv_screen_active() == s_panel", LAB)
        has(self, (FW / "ui_micro.c").read_text(), "never over another buzz")

    def test_purr_deeper_click_stronger_fast_up(self):   # 10:03 PM
        has(self, (FW / "haptic_lab_logic.h").read_text(), "#define HL_CLICK_LV      104")
        has(self, LOGIC, '{ "Music up, fast", "Quicker, harder climb", false, 9,', "fade to swell, 43 -> 127")

    def test_silent_text_right(self):   # 10:06 PM: bell left, Silent right
        has(self, (FW / "nav.c").read_text(), "lv_obj_align(s_incog_label, LV_ALIGN_RIGHT_MID, -22, 0);")

    def test_purr_on_off(self):   # 10:09 PM
        has(self, LOGIC, '{ "Purr on", "Faint, swelling to full", false, 30,', '{ "Purr off", "Full, fading to faint", false, 30,', '{ "Purr, quick", "Low, then a late swell", false, 15,')
        has(self, LAB, "item = i == on + 1 ? off : i - 1;")

    def test_click_volume_setting(self):   # 10:15 PM: a Click volume slider; gain, not smaller samples
        has(self, LAB, 'slider(pg, "Click volume", &s_click_vol_ui, 0, 100, " %", click_vol_changed)->done = click_vol_done;', "if (s->done) s->done();", "click_vol_slider(pg);")
        has(self, (FW / "audio.c").read_text(), "audio_volume() * audio_click_volume() / 100", '"click_vol"')

    def test_tap_click_everywhere(self):   # 10:21 PM: switcher, settings, approvals, to-dos
        has(self, (FW / "ui_micro.c").read_text(), "lv_indev_add_event_cb(in, tap_any_cb, LV_EVENT_CLICKED, NULL);",
            "lv_obj_get_width(o) >= 440 || lv_obj_get_event_count(o) == 0")
        has(self, (FW / "nav.c").read_text(), "ui_micro_tap_everywhere();")


if __name__ == "__main__":
    unittest.main()
