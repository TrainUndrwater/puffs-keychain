"""Slow taps (26 Dec: 400-610 ms against ~130, with ESP_ERR_INVALID_STATE on the DA7280's bus): every odd
buzz's line is followed by a short "buzz why:" line with the amplifier's state at the buzz's start and its
I2C failures split into NACKs and timeouts (IDF 5.5 returns ESP_ERR_INVALID_STATE for both; told apart
by how long the failed transfer took). Logging only."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
HAPTIC = (ROOT / "haptic.c").read_text()
AUDIO = (ROOT / "audio.c").read_text()
AUDIO_H = (ROOT / "audio.h").read_text()


def body(src, sig):
    b = src[src.index(sig):]
    return b[:b.index("\n}\n")]


class BuzzWhy(unittest.TestCase):
    def test_amp_getter(self):
        self.assertIn("int audio_amp_on_ms_ago(void);", AUDIO_H)
        g = body(AUDIO, "int audio_amp_on_ms_ago(void)")
        self.assertIn("if (!s_amp_on) return -1;", g)
        # both places that power the amplifier stamp the time
        self.assertEqual(AUDIO.count("amp_on_mark();"), 2)
        self.assertIn("static volatile uint32_t s_amp_on_ms;", AUDIO)

    def test_failures_split_by_time(self):
        n = body(HAPTIC, "static void i2c_note(int64_t t, esp_err_t e, uint8_t reg)")
        self.assertIn("if (d >= I2C_WAITED_US) { s_i2c_tmo++; s_i2c_last_kind = 't'; } else { s_i2c_nack++;", n)
        self.assertLess(n.index("if (e == ESP_OK) return;"), n.index("I2C_WAITED_US"))   # failures only
        self.assertIn("#define I2C_WAITED_US 5000", HAPTIC)

    def test_both_paths_note_the_start(self):
        for sig in ("static void play_seq(const hl_seq_t *q, const char *name)",
                    "static void play_events(const hx_pattern_t *p)"):
            b = body(HAPTIC, sig)
            self.assertLess(b.index("buzz_start_note();"), b.index("int64_t t0 = esp_timer_get_time();"), sig)
        s = body(HAPTIC, "static void buzz_start_note(void)")
        self.assertIn("s_amp_ms_ago = audio_amp_on_ms_ago();", s)
        self.assertIn("s_i2c_nack = s_i2c_tmo", s)

    def test_why_line(self):
        t = body(HAPTIC, "static void tally(const char *name")
        fmt = '"buzz why: amp %s; I2C fails %d nack %d timeout, last %s %d ms"'
        self.assertIn(fmt, t)
        self.assertGreater(t.index(fmt), t.index('"buzz %s: %.15s'))   # right after the odd buzz's line
        # longest case well inside use_log's 112 characters
        longest = "buzz why: amp on 2147483647 ms; I2C fails 9999 nack 9999 timeout, last timeout 9999 ms"
        self.assertLess(len(longest), 112)
        # fps_report counts "buzz slow:" lines; this one must not count twice
        odd = re.compile(r"^(\S+ \S+) \+\d+s (buzz (?:cut short|slow|fault): .+)")
        self.assertIsNone(odd.match("2026-12-26 10:00:00 +5s " + longest))


if __name__ == "__main__":
    unittest.main()
