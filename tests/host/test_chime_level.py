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
        self.assertIn('storage_event("answer voice: %.1f s from the Mac, %.1f s played (peak %d, volume %d%s%s%s%s)"', t)
