"""29 Dec: in a talk an older moving drawing or a camera clip took 340-400 ms to fetch each frame. The frame was being read
ahead, late; the player stood 300 ms for it, gave up, and read the same frame again itself. player_read runs here as it is
in camplay.c, on a made-up clock and a made-up reader."""
import pathlib
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
SIM = r"""
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "camplay_logic.h"
#define pdTRUE 1
#define pdMS_TO_TICKS(x) (x)
static struct { int gen; } s = { 1 };
static struct { char id[24]; int i, n, cap; uint8_t *buf; int st; bool busy; } s_pf;
static uint8_t *s_pj; static int s_pj_cap; static unsigned s_pf_hits;
static long long clk, ready_at; static int reader_ms, own, ahead_reads, close_at;
static void lock(void) {} static void unlock(void) {}
static int64_t now_ms(void) { return clk; }
static void run(void) { if (s_pf.st == 1 && s_pf.busy && clk >= ready_at) { s_pf.st = 2; s_pf.busy = false; s_pf.n = 100; } if (close_at && clk >= close_at) s.gen = 2; }
static int ulTaskNotifyTake(int a, int t) { clk += t; run(); return 0; }
static int file_read(const char *id, int i, uint8_t **b, int *cap) { own++; clk += 90; run(); return 100; }
static void pf_ask(const char *id, int i) { if (s_pf.busy) return; ahead_reads++; snprintf(s_pf.id, 24, "%s", id); s_pf.i = i; s_pf.st = 1; s_pf.busy = true; ready_at = clk + reader_ms; }
"""
MAIN = r"""
int main(int c, char **v) {   /* reader's ms a frame, frames, closed at */
    reader_ms = atoi(v[1]); int n = atoi(v[2]); close_at = atoi(v[3]); long long fetch = 0;
    for (int i = 0; i < n; i++) { long long t = clk; int g = s.gen; if (player_read("d1", i, g) != 100) return 1; fetch += clk - t; clk += 100; run(); if (s.gen != g) break; }
    printf("%d %d %lld %lld\n", own, ahead_reads, fetch, clk);
}
"""


class ReadAhead(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        src = (FW / "camplay.c").read_text()
        f = src[src.index("#define PF_STUCK_MS"):]
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "t.c").write_text(SIM + f[:f.index("\n}\n") + 3] + MAIN)
        cls.exe = d / "t"
        subprocess.run(["cc", "-O1", "-Wall", "-Werror", "-I", str(FW), "-o", str(cls.exe), str(d / "t.c"), str(FW / "camplay_logic.c")], check=True)

    def play(self, reader_ms, n, closed=0):
        r = subprocess.run([self.exe, str(reader_ms), str(n), str(closed)], check=True, capture_output=True, text=True, timeout=10)
        return [int(x) for x in r.stdout.split()]

    def test_in_time_as_before(self):
        own, ahead, fetch, _ = self.play(60, 50)
        self.assertEqual((own, ahead), (1, 50))    # the first frame, then every one read ahead
        self.assertLess(fetch, 50 * 3)

    def test_late_is_never_read_twice(self):
        own, ahead, fetch, _ = self.play(450, 100)
        self.assertLessEqual(own + ahead, 101)     # a read a frame (and the one after the last)
        self.assertLess(fetch / 100, 115)          # was 340-400: nearly all the player's own 90 ms reads

    def test_tried_again_later(self):
        _, ahead, _, _ = self.play(450, 100)
        self.assertGreaterEqual(ahead, 4)          # a talk that ended: ahead again within a loop or two

    def test_a_closed_clip_is_not_waited_for(self):
        *_, clk = self.play(1900, 3, 250)
        self.assertLess(clk, 700)

    def test_a_hung_card_does_not_hold_it_for_good(self):
        *_, clk = self.play(10 ** 7, 3)
        self.assertLess(clk, 5000)


if __name__ == "__main__":
    unittest.main()
