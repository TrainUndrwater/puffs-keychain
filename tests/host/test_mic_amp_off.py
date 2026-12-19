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
        self.assertIn("ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50));", cap)
        self.assertIn("esp_codec_dev_open(s_mic, &s_fs)", cap)       # and back for an ask
        self.assertIn("s_preroll_fill = 0;", cap)                    # nothing stale goes into a question
        self.assertIn('ESP_LOGI(TAG, "mic: on in %d ms", s_mic_open_ms);', cap)

    def test_who_wakes_it(self):
        # turn by turn (TALK_OVER off): closed while it speaks
        self.assertIn("audio_mic_hold(AUDIO_MIC_MAIN, ready || talk == TALK_ASKING);", MAIN)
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


if __name__ == "__main__":
    unittest.main()
