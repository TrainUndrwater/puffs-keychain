"""Voice notes' words, wave, ids, intent and log line (vnotes_logic.c), and the recorder's own rules (audio.c, vnotes.c)."""
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
MAIN = r'''
#include "vnotes_logic.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void dur(unsigned s) { char b[16]; vn_dur(b, sizeof b, s); printf("%s\n", b); }
static void when(time_t a, time_t n) { char b[40]; vn_when(b, sizeof b, a, n); printf("[%s]\n", b); }
static void meta(int st, int left) { char b[72]; vn_meta(b, sizeof b, st, "Today, 2:10 PM", left); printf("%s\n", b); }
int main(int c, char **v)
{
    if (!strcmp(v[1], "want")) { for (int i = 2; i < c; i++) putchar('0' + vn_wants_note(v[i])); return 0; }
    if (!strcmp(v[1], "id")) { for (int i = 2; i < c; i++) putchar('0' + vn_id_ok(v[i])); return 0; }
    setenv("TZ", "PST8PDT,M3.2.0,M11.1.0", 1); tzset();
    if (!strcmp(v[1], "words")) {
        dur(0); dur(48); dur(1122); dur(3723);
        time_t n = 1798315800;   // Sat 26 Dec 2026 12:10 PM Pacific
        when(n - 60, n); when(n - 13 * 3600, n); when(n - 4 * 86400, n); when(n - 7 * 86400, n); when(0, n);
        when(1793523600 - 86400, 1793523600);   // over the clocks going back (1 Nov 2026)
        for (int s = 0; s < 4; s++) meta(s, 2); meta(VN_DONE, 1); meta(VN_DONE, 0);
        vn_rec_t r = { .id = "20261226T191500Z_note", .chat = true, .end = VN_END_CARD, .rec_ms = 12345, .pause_ms = 900, .lost_ms = 40, .peak_db = -13.6f, .saved = true };
        char b[176]; vn_log_line(b, sizeof b, &r); puts(b);
        return 0;
    }
    // the wave: loud first half, quiet second, at three lengths; then silence, then nothing
    for (int k = 0; k < 3; k++) {
        vn_wave_t w; uint8_t b[VN_BARS]; long n[] = { 500, 45000, 720000 };   // 10 s, 15 min, 4 h
        vn_wave_reset(&w);
        for (long i = 0; i < n[k]; i++) vn_wave_add(&w, i < n[k] / 2 ? -12 : -48);
        vn_wave_bars(&w, b);
        printf("%d %d %d %d %d\n", b[0], b[18], b[24], b[41], w.n <= VN_BARS * 2);
    }
    vn_wave_t w; uint8_t b[VN_BARS]; vn_wave_reset(&w); vn_wave_bars(&w, b); printf("%d\n", b[0]);
    printf("%d %d %d\n", vn_level(-90), vn_level(-36), vn_level(0));
}
'''


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.t = tempfile.TemporaryDirectory()
        (Path(cls.t.name) / "m.c").write_text(MAIN)
        subprocess.run(["cc", "-Wall", "-Werror", "-Wno-misleading-indentation", "-fsanitize=address,undefined", f"-I{FW}", f"{cls.t.name}/m.c",
                        str(FW / "vnotes_logic.c"), "-o", f"{cls.t.name}/m"], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.t.cleanup()

    def go(self, *a):
        return subprocess.run([f"{self.t.name}/m", *a], check=True, capture_output=True, text=True).stdout

    def test_words(self):
        self.assertEqual(self.go("words").split("\n"), [
            "0:00", "0:48", "18:42", "1:02:03",
            "[Today, 12:09 PM]", "[Yesterday, 11:10 PM]", "[Tue, 12:10 PM]", "[Dec 19, 12:10 PM]", "[]", "[Yesterday, 2:00 AM]",
            "Saved. Waiting for your Mac", "Writing it up", "Today, 2:10 PM \u00b7 2 to-dos", "Today, 2:10 PM \u00b7 No words heard",
            "Today, 2:10 PM \u00b7 1 to-do", "Today, 2:10 PM",
            "vnote id=20261226T191500Z_note from=chat end=card rec_s=12.3 pause_s=0.9 lost_ms=40 peak_db=-14 saved=yes", ""])

    def test_wave_keeps_its_shape_at_any_length(self):
        *lengths, empty, levels = self.go("wave").strip().split("\n")
        for row in lengths:
            self.assertEqual(row, "100 100 25 25 1")
        self.assertEqual(empty, "0")
        self.assertEqual(levels, "0 50 100")

    def test_asks_for_a_new_note(self):
        yes = ["Take a voice note", "Start a voice memo please.", "Can you record this meeting?", "Hey, start recording",
               "I'd like to make a voice note", "record this conversation", "Open a new voice note"]
        no = ["What was in my last voice note?", "What's in the voice note from yesterday", "Play the voice note about paint",
              "Did I record the meeting?", "Remind me to record the show", "Play the new record", "Stop the voice note", "",
              "Take a note that the bins go out Tuesday", "Don't record this"]
        self.assertEqual(self.go("want", *yes), "1" * len(yes))
        self.assertEqual(self.go("want", *no), "0" * len(no))

    def test_ids_are_only_our_own_names(self):
        self.assertEqual(self.go("id", "20261226T191500Z_note", "20261226T191500Z_note_2", "boot00012-0003_note",
                                 "../secrets_note", "20261226T191500Z_amb", "_note", "a/b_note", "x_note.wav", "20261226T191500Z_note_22"), "111000000")


class Recorder(unittest.TestCase):
    A = (FW / "audio.c").read_text()
    V = (FW / "vnotes.c").read_text()

    def test_paused_keeps_the_file_open_and_writes_nothing(self):
        i = self.A.index("if (note && atomic_load(&s_note_paused))")
        self.assertNotIn("send_audio", self.A[i:self.A.index("} else if", i)])

    def test_a_crash_loses_seconds_not_the_meeting(self):
        self.assertIn("fsync(fileno(f));", self.A)
        self.assertRegex(self.A, r"#define NOTE_SYNC_BYTES\s+\(SAMPLE_RATE \* 2 \* 15\)")

    def test_a_full_card_ends_it_and_keeps_what_is_there(self):
        self.assertIn("if (written) failed = false;", self.A)
        self.assertIn("card ? VN_END_CARD : VN_END_LIMIT", self.A)

    def test_every_recording_is_logged_even_one_that_never_began(self):
        self.assertEqual(self.A.count("s_note_done(&"), 2)
        self.assertLess(self.V.index('use_log("%s", line);'), self.V.index("if (!r->saved) return;"))

    def test_the_longest_line_fits_the_log(self):   # cut, it would lose saved=, the one that matters most
        import re
        w = int(re.search(r"#define W (\d+)", (FW / "use_log.c").read_text()).group(1))
        longest = "vnote id=20261226T191500Z_note_2 from=chat end=battery rec_s=14400.0 pause_s=86400.0 lost_ms=1000000 peak_db=-90 saved=yes"
        self.assertLess(len(longest), w)
        self.assertIn(f"char u[{w}]; while (use_log_take(u, sizeof(u)))", (FW / "main.c").read_text())

    def test_the_log_never_has_what_was_said(self):
        for line in self.V.split("\n"):
            if "use_log(" in line or "storage_event(" in line or "ESP_LOG" in line:
                self.assertNotRegex(line, r"summary|transcript|title|todo\[")

    def test_only_what_the_mac_has_is_ever_removed(self):
        prune = self.V[self.V.index("static void prune"):self.V.index("static void list_read")]
        self.assertIn("it.state == VN_SAVED) continue;", prune)
        self.assertNotIn("STORAGE_INBOX", prune)

    def test_tasks_live_in_psram(self):
        self.assertNotRegex(self.V, r"xTaskCreate(PinnedToCore)?\(")


if __name__ == "__main__":
    unittest.main()
