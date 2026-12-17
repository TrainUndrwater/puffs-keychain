"""No "Read aloud" switch (owner, 15 Dec 5:59 PM): it was off while testing, so the Mac made every
answer's voice and the keychain dropped it. Answers are always spoken; Silent is the one mute."""
import unittest
from pathlib import Path

M = Path(__file__).resolve().parents[2] / "firmware" / "main"
NAV, AUDIO_C, AUDIO_H, TALK = ((M / f).read_text() for f in ("nav.c", "audio.c", "audio.h", "talk.c"))


class NoReadAloud(unittest.TestCase):
    def test_no_switch_in_settings(self):
        self.assertNotIn('"Read aloud"', NAV)
        self.assertNotIn("s_set_aloud", NAV)

    def test_no_saved_setting(self):
        for src in (AUDIO_C, AUDIO_H, NAV, TALK):
            self.assertNotIn("read_aloud", src)
        self.assertNotIn('nvs_get_u8(n, "aloud"', AUDIO_C)   # an old saved "off" is never read back

    def test_voice_plays_unless_hushed(self):
        self.assertIn("if (SPEAKER_ON && !s_hush) { audio_play(samples, got / 2);", TALK)

    def test_silent_still_mutes(self):
        self.assertIn('if (audio_incognito()) esp_http_client_set_header(c, "X-Puffs-Silent", "1");', TALK)


if __name__ == "__main__":
    unittest.main()
