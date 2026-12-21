"""Chimes in line with the speaking voice (owner, 13 Dec 6:48 PM): every chime style and the error
cue 4 dB down; the volume setting and its 10% floor stay as they were."""
import unittest
from pathlib import Path

A = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "audio.c").read_text()


class ChimeLevel(unittest.TestCase):
    def test_trim(self):
        self.assertIn("#define CHIME_TRIM 0.631f   // -4 dB", A)

    def test_every_chime_and_the_error_cue(self):
        self.assertIn("* gain) * CHIME_TRIM * 32767 / peak;", A)    # all styles, both variants
        self.assertIn("float g = 0.45f * CHIME_TRIM * 32767 / peak;", A)   # the error cue

    def test_voice_untouched(self):
        self.assertIn("float x = s * (s_boost ? 3.0f : 2.0f) / 32768.0f;", A)


class SilentAnswerOnRecord(unittest.TestCase):
    def test_answer_voice_in_events_log(self):
        t = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "talk.c").read_text()
        self.assertIn('storage_event("answer voice: %.1f s from the Mac, %.1f s played (peak %d, volume %d%s%s%s)"', t)


class AskEndOnRecord(unittest.TestCase):
    """Owner, 16 Dec 9:03 AM: a follow-up sent only "What's..." off USB; every ask's end now says why in events.log."""
    def test_reasons(self):
        m = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "main.c").read_text()
        self.assertIn('storage_event("ask ended (%s, %s): %lld ms, %u samples, voice heard %d, quiet %u ms, %u chars of live words"', m)
        for why in ("BOOT press", "Messages closed", "max length", "no speech", "pause after voice",
                    "live words stopped", "live words stalled"):
            self.assertIn(f'"{why}"', m)
        self.assertIn('storage_event("ask ended (BOOT let go): %u samples", (unsigned)n);', m)


class FollowUpShowsAtTheChime(unittest.TestCase):
    """Owner, 16 Dec 9:07 AM: a delay between the chime and the equalizer; every turn offers to listen."""
    def test_arc_with_the_chime(self):
        m = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "main.c").read_text()
        self.assertIn("bool listen_ui = ready && hf_chimed && !(chat_hf_over && !home_hf);", m)
        self.assertIn("nav_chat_handsfree((listen_ui && !home_hf) || live_chat_listening());", m)
        self.assertIn("(listen_ui_chat && nav_chat_open())) mood = MOOD_ASKING;", m)
        self.assertIn("((home_listening || listen_ui_home) && now_ms() < home_conv_until)", m)

    def test_home_follow_up_stays_quiet(self):
        # owner, 9 Dec: chimes only start and end a conversation; the arc still shows at once
        m = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "main.c").read_text()
        self.assertIn("bool quiet = home_hf;", m)
