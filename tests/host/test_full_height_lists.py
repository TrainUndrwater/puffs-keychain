"""Haptics and Settings run to the bottom of the round screen (owner, 17 Dec 11:29 AM: the bottom ~10%
was black, the lists stopped at 392 px). Swipe-up-to-close stays, on a transparent strip over the list."""
import os, re, unittest

M = os.path.join(os.path.dirname(__file__), '..', '..', 'firmware', 'main')
rd = lambda f: open(os.path.join(M, f)).read()


class FullHeightLists(unittest.TestCase):
    def test_no_short_lists(self):
        for f in ('nav.c', 'haptic_lab.c', 'watch.c', 'music.c'):
            self.assertIsNone(re.search(r'lv_obj_set_size\(\w+, 466, 3[89]\d\)', rd(f)), f)
        self.assertIn('lv_obj_set_size(s_set_scroll, 466, 466);', rd('nav.c'))
        self.assertIn('lv_obj_set_size(s_scroll, 466, 466);', rd('haptic_lab.c'))

    def test_close_strip_kept(self):
        d = rd('ui_drag.c')
        self.assertIn('lv_obj_t *ui_close_strip(lv_obj_t *panel)', d)
        self.assertIn('LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_EVENT_BUBBLE', d)
        self.assertNotIn('ui_close_strip(s_settings);', rd('nav.c'))   # 20 Dec: no bottom-edge close (NoBottomEdgeClose)
        self.assertNotIn('UI_CLOSE_STRIP_Y', rd('haptic_lab.c'))


if __name__ == '__main__':
    unittest.main()


class SlidersNoTapClick(unittest.TestCase):
    """17 Dec 11:38 AM: dragging Volume feel B buzzed more than its 1 % clicks. Haptics sliders are marked as
    having their own haptic, so the touch-wide tap Click never fires on them; B plays only its detents."""
    def test_tracks_marked(self):
        lab = rd('haptic_lab.c')
        self.assertIn('lv_obj_add_flag(s->track, UI_PRESS_OWN_HAPTIC);', lab)
        self.assertIn('if (lv_obj_has_flag(o, UI_PRESS_OWN_HAPTIC)) return;', rd('ui_micro.c'))


class StaticCalibration(unittest.TestCase):
    """17 Dec 11:39 AM: assembled, calibration is static. The closed-case resonance is the default when nothing is
    saved; nothing measures at boot or on a buzz by itself; the Resonance card's remeasure still can."""
    def test_case_default(self):
        h = rd('haptic.c')
        self.assertIn('#define HAPTIC_CASE_PER 4740', h)
        self.assertIn('s_res_per = HAPTIC_CASE_PER;\n    s_res_saved = true;', h)
        self.assertIn('else if (track && !s_res_saved) res_measure(false);', h)
        self.assertIn('res_measure(true);', h)   # manual remeasure kept
        self.assertEqual(h.count('"lra_per2"'), 2)   # a new key: saves from before the case (162 Hz) no longer win
        self.assertNotIn('"lra_per"', h)
        self.assertEqual(h.count('res_measure('), 3)   # definition, the guarded buzz path, the remeasure


class BrakeSignedWithKick(unittest.TestCase):
    """17 Dec 11:45 AM: Click edited stronger played a long buzz. With kick start on the chip reads the drive as
    unsigned, so the -100 brake was a forward push. The brake drops acceleration (signed) at resonance too, the
    config goes back to plain after every pattern, and a newer press still cuts the playing one short."""
    def test_brake(self):
        h = rd('haptic.c')
        self.assertIn('if (i && q->s[i].level < 0 && !sm) {', h)
        self.assertIn('wr(DA_TOP_CFG1, base & ~DA_CFG1_ACCEL);', h)
        self.assertIn('    wr(DA_TOP_CFG1, base);   // at rest', h)
        self.assertIn('if (CUT_IN()) { done = i + 1; break; }   // a newer pattern (or a stop) cuts this one short', h)


class SameTapEveryTime(unittest.TestCase):
    """17 Dec 11:47 AM: UI (every tap) felt different on the second tap. A kick start held at the ceiling no longer
    makes later plays kick-less: nothing is learned between plays."""
    def test_nothing_learned(self):
        h = rd('haptic.c')
        self.assertNotIn('s_no_kick[s_no_kick_n++]', h)


class EverySliderClicks(unittest.TestCase):
    """17 Dec 1:04 PM: Volume feel B is the standard for every slider: one vibrate-only click per 1 % of the range
    crossed, 26 ms apart, at most 2 waiting, none after the finger lifts; a tap sets quietly. Music up / down gone."""
    def test_helper(self):
        u, h = rd('ui_micro.c'), rd('ui_micro.h')
        self.assertIn('#define UI_DETENT_GAP_MS 26', h)
        self.assertIn('#define UI_DETENT_MAX 1', h)
        self.assertIn('haptic_click("detent", false);', u)
        self.assertIn('void ui_detent_end(void) { s_det_pend = 0; }', u)

    def test_every_slider(self):
        lab, nav, mus = rd('haptic_lab.c'), rd('nav.c'), rd('music.c')
        self.assertIn('ui_detent_begin(&s->det, *s->v, s->min, s->max);', lab)            # Strength, Click volume, Edit, Make
        self.assertIn('if (code != LV_EVENT_RELEASED && !s->quiet) ui_detent_move(&s->det, v, s->min, s->max);', lab)
        self.assertIn('if (!tap && !s->quiet) ui_detent_end();', lab)
        self.assertIn('ui_detent_begin(&pl->det, pl->pct, pl->min, 100);', nav)   # Brightness, Volume
        self.assertIn('else ui_detent_move(&pl->det, pct, pl->min, 100);', nav)
        self.assertIn('ui_detent_move(&s_vdet, v, 0, 100);', mus)                          # Sonos volume
        self.assertNotIn('HL_UP', mus + lab + nav)
        self.assertEqual(rd('haptic_lab_logic.c').count('"Music up'), 0)

    def test_count(self):
        import ctypes, subprocess, tempfile
        d = tempfile.mkdtemp()
        so = os.path.join(d, 'l.so')
        subprocess.check_call(['cc', '-shared', '-fPIC', '-o', so, os.path.join(M, 'haptic_lab_logic.c'), '-I', M])
        L = ctypes.CDLL(so)
        self.assertEqual(L.hl_detent_pending(0, 1, 2), 1)   # 1 -> 2: one
        self.assertEqual(L.hl_detent_pending(0, 2, 2), 2)   # 1 -> 3: two
        self.assertEqual(L.hl_detent_pending(0, 40, 2), 2)  # a flick: capped

class BrakeHalfCycle(unittest.TestCase):
    """17 Dec 11:50 AM: Crisp stop's 6 ms reverse was a whole 158 Hz cycle, ending in step and setting the motor
    going again. The brake is half a cycle from the saved resonance, inside DRO, acceleration off, then drive off."""
    def test_half_cycle(self):
        h = rd('haptic.c')
        self.assertIn('static int brake_us(void) { return (int)(s_res_per * 1.33332f / 2.0f + 0.5f); }', h)
        play = h[h.index('static void play_seq'):]
        play = play[:play.index('\n}\n')]
        br = play[play.index('if (i && q->s[i].level < 0 && !sm) {'):play.index('continue;')]
        self.assertIn('wr(DA_TOP_CFG1, base & ~DA_CFG1_ACCEL);', br)
        self.assertLess(br.index('esp_rom_delay_us(brake_us());'), br.index('drive_off();'))
        self.assertLess(br.index('wr(DA_TOP_CTL2, drive_val(q->s[i].level, true));'), br.index('drive_off();'))
        self.assertEqual(br[:br.index('drive_off();')].count('DA_MODE_DRO'), 0)   # no DRO re-entry for the brake
        self.assertEqual(round(4740 * 1.33332 / 2), 3160)   # 158 Hz: 3.16 ms


class ClickKeepsItsKick(unittest.TestCase):
    """17 Dec 12:39 PM: UI (every tap) all over the place again after kick start was taken off clicks (and a
    6.3 ms kick-less drive put in), where at 11:56 AM, with the kick, taps felt steady. Clicks keep the kick;
    nothing is learned between plays and the brake stays a true half-cycle reverse."""
    def test_kick(self):
        h = rd('haptic.c')
        self.assertNotIn('cfg &= ~DA_CFG1_ACCEL;\n    bool kick', h.replace('if ((cfg & DA_CFG1_ACCEL) && no_kick(hash)) cfg &= ~DA_CFG1_ACCEL;\n', ''))
        self.assertNotIn('cycle_us', h)
        self.assertNotIn('s_no_kick[s_no_kick_n++]', h)
        self.assertIn('esp_rom_delay_us(brake_us());', h)


class HapticStackAndReprobe(unittest.TestCase):
    """17 Dec 12:01 PM: the haptic task overflowed its 3.5 KB stack (the per-buzz log opens events.log on the SD
    card) and the keychain restarted; after it, no motor found. 7 KB stack; a missing motor is looked for again
    on a wanted buzz every 3 s, not once."""
    def test_stack(self):
        h = rd('haptic.c')
        self.assertIn('xTaskCreatePinnedToCoreWithCaps(haptic_task, "haptic", 10240,', h)
        # a missing motor is looked for again on the haptic_probe task (haptic_bus_logic.h hp_late_due), never from the caller
        self.assertIn('bool look = hp_late_due(&s_late, ms);', h)


class NoSuchPatternIsSafe(unittest.TestCase):
    """17 Dec 1:06 PM: a host test asked for a pattern that was just removed and Python crashed in hl_tune_apply.
    No pattern (an index past the end) plays nothing and never reads through NULL."""
    def test_null(self):
        import ctypes, subprocess, tempfile
        so = os.path.join(tempfile.mkdtemp(), 'l.so')
        subprocess.check_call(['cc', '-shared', '-fPIC', '-o', so, os.path.join(M, 'haptic_lab_logic.c'), os.path.join(M, 'haptic_logic.c'), '-I', M])
        L = ctypes.CDLL(so)
        L.hl_preset.restype = ctypes.c_void_p
        L.hl_preset_count.restype = ctypes.c_int
        self.assertIsNone(L.hl_preset(L.hl_preset_count()))
        out = (ctypes.c_uint8 * 1024)(*([0xAA] * 1024))
        L.hl_tune_apply(None, None, out)
        self.assertEqual(out[0], 0)   # n = 0


class HapticLogOffTheCard(unittest.TestCase):
    """1:03 PM coredump: stack overflow in task haptic during a Volume feel drag (per-buzz events.log writes);
    the motor then stopped answering. Detent and tap lines go to serial only; the task has 10 KB."""
    def test(self):
        h = rd('haptic.c')
        self.assertIn('(haptic_quick(name) ? haptic_log_serial : storage_event)("haptic: %s steps', h)
        self.assertIn('"haptic", 10240, NULL, 11, &s_task, 1, MALLOC_CAP_SPIRAM)', h)
