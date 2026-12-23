"""Battery (owner, 17 Dec 10:36 PM): the mics are open only while something listens, and the
speaker's amplifier is cut after 5 s of quiet."""
import unittest
from pathlib import Path

M = Path(__file__).resolve().parents[2] / "firmware" / "main"
A = (M / "audio.c").read_text()
MAIN = (M / "main.c").read_text()


class MicAmpOff(unittest.TestCase):
    def test_mic_closes_when_nothing_listens(self):
        cap = A[A.index("static void capture_task(void *arg)"):]
        cap = cap[:cap.index("esp_codec_dev_read(s_mic")]
        for need in ("atomic_load(&s_ptt_on)", "atomic_load(&s_session) != SESS_NONE", "atomic_load(&s_req_toggle_note)",
                     "atomic_load(&s_ambient_enabled)", "atomic_load(&s_mic_holds)", "(TALK_OVER_ON && s_spk_held)", "MIC_ALWAYS"):
            self.assertIn(need, cap)
        self.assertIn("esp_codec_dev_close(s_mic);", cap)            # RX stopped: the ES7210 off, nothing read
        self.assertIn("ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(pwrsleep_light_on() ? 1000 : 50));", cap)
        self.assertIn("esp_codec_dev_open(s_mic, &s_fs)", cap)       # and back for an ask
        self.assertIn("s_preroll_fill = 0;", cap)                    # nothing stale goes into a question
        self.assertIn('ESP_LOGI(TAG, "mic: on in %d ms", s_mic_open_ms);', cap)

    def test_who_wakes_it(self):
        # turn by turn (TALK_OVER off): closed while it speaks
        self.assertIn("audio_mic_hold(AUDIO_MIC_MAIN, ready || take_on || talk == TALK_ASKING);", MAIN)
        self.assertIn("#define TALK_OVER_ON 0", A)
        self.assertIn("if (on && TALK_OVER_ON) mic_poke();", A)
        self.assertIn("audio_mic_hold(AUDIO_MIC_SELFTEST, true);", (M / "selftest.c").read_text())
        b = A[A.index("void audio_ptt_begin(void)"):]
        self.assertIn("mic_poke();", b[:b.index("\n}\n")])

    def test_amp(self):
        self.assertIn("#define AMP_IDLE_US   5000000", A)
        self.assertIn("gpio_set_level(AMP_IO, 0);", A)
        self.assertIn("if (s_spk) amp_maybe_off(s_spk_held || click_warm());", A)
        after = A[A.index("static void amp_maybe_off(bool keep)"):]
        self.assertNotIn("esp_codec_dev_set_out_mute(s_spk, false)", after)   # every unmute powers the amp first

    def test_codec_off_on_the_dot(self):
        # 21 Dec: 6 %/h on the green dot with the chip asleep 97% of the time. The speaker's codec stayed on all night.
        rest = A[A.index("void audio_rest(void)"):]
        rest = rest[:rest.index("\n}\n")]
        self.assertIn("esp_codec_dev_close(s_spk);", rest)
        self.assertIn("if (s_codec_on && !s_amp_on && !s_mic_is_open && esp_timer_get_time() - s_codec_used_us > AMP_IDLE_US) {", rest)
        self.assertLess(MAIN.index("audio_rest();"), MAIN.index("pwrsleep_nap(DOT_NAP_MS)"))
        self.assertLess(MAIN.index("if (dot_nap_ok("), MAIN.index("audio_rest();"))   # nowhere but in a nap
        self.assertEqual(MAIN.count("audio_rest();"), 2)   # the nap, and the light dot (21 Dec)

    def test_codec_back_before_sound_and_mics(self):
        # a closed codec takes no volume, no unmute and no samples
        mute = A[A.index("static void spk_mute(bool mute)"):]
        self.assertLess(mute.index("bool woke = !mute && codec_wake();"), mute.index("esp_codec_dev_set_out_mute(s_spk, mute);"))
        self.assertEqual(A.count("esp_codec_dev_set_out_vol("), 3)      # spk_vol, once at boot, and audio_volume_apply:
        self.assertIn("if (s_codec_on && s_spk_held) esp_codec_dev_set_out_vol(", A)   # that one only to an open codec, never waking it
        cap = A[A.index("static void capture_task(void *arg)"):]
        self.assertLess(cap.index("codec_wake();"), cap.index("esp_codec_dev_open(s_mic, &s_fs)"))


if __name__ == "__main__":
    unittest.main()
