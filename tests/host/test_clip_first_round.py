"""31 Dec: an alert's clip played its first round at 1.8-3 fps. One request a frame cost ~140 ms each on top of its bytes,
the clip started on its first frame and then showed each as it came, and a still fetched before its clip was made (3 of 5
alerts) left the clip to a wait of 8 s and a request and a decode at a time. cache_clip runs here as it is in camplay.c,
against a made-up Mac and a made-up clock."""
import pathlib
import re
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
#include <sys/stat.h>
#include <unistd.h>
#include "camplay_logic.h"
typedef bool (*watch_frame_fn)(void *ctx, int i, int total, char *jpg, int n);
#define CAMDIR "cams"
#define STILL_I 99
#define JPG_MAX (128 * 1024)
#define TAG ""
#define ESP_LOGW(...) (void)0
#define ESP_LOGI(...) (void)0
#define perf_note(...) (void)0
#define use_log(...) (void)0
#define mem_note(x) notes++
static struct { bool on; } s;
static long long clk, go_at = -1; static int notes, asks, done_n = -1, go_have;
static int64_t now_ms(void) { return clk; }
static void lock(void) {} static void unlock(void) {}
static void poke_player(void) {}
static uint8_t *s_jpg; static int64_t s_jpg_used;
static bool jpg_buf(void) { if (!s_jpg) s_jpg = malloc(JPG_MAX); return true; }
static bool cam_alert_id_ok(const char *i) { return true; } static bool storage_ready(void) { return true; }
static bool sync_connected(void) { return true; } static bool talk_busy(void) { return false; } static bool mac_known_offline(void) { return false; }
static int card_frames(const char *id, long long *at) { return done_n; }
static void card_done(const char *id, int n) { done_n = n; }
static void camplay_fetch(void) {}
static char s_known[24]; static bool known(const char *id) { return !strcmp(s_known, id); } static void remember(const char *id) { strcpy(s_known, id); }
static bool camplay_gallery_clip(const char *id) { return false; }
/* the Mac: each request, then each frame, takes its time */
static int req_ms, frame_ms, made_at, old_mac, cut_at; 
void watch_request_frames(const char *path, int first, char *buf, int cap, int t, int *st, watch_frame_fn each, void *ctx)
{
    asks++; clk += req_ms;
    if (!strstr(path, "&f=jpg&all=1")) exit(9);
    if (clk < made_at || first >= 25) { *st = 404; return; }
    *st = 200;
    for (int i = first; i < 25; i++) {
        if (cut_at && i == cut_at) { cut_at = 0; *st = 200; return; }
        clk += frame_ms; memcpy(buf, "\xff\xd8 jpg", 6);
        if (!each(ctx, i, old_mac ? 0 : 25, buf, 6) || old_mac) return;
    }
}
"""
MAIN = r"""
int main(int c, char **v) {
    req_ms = atoi(v[1]); frame_ms = atoi(v[2]); made_at = atoi(v[3]); old_mac = atoi(v[4]); cut_at = atoi(v[5]);
    camplay_cache("c1");
    while (!known("c1") && clk < 60000 && *s_later) { clk += 100; camplay_cache_later(); }
    printf("%d %d %d %lld\n", asks, done_n, notes, clk);
}
"""


def between(s, a, b):
    return s[s.index(a):s.index(b, s.index(a))]


class FirstRound(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.play = (FW / "camplay.c").read_text()
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "t.c").write_text(SIM + between(cls.play, "static char s_coming[24];", "static void rm_dir(") + MAIN)
        cls.exe = d / "t"
        subprocess.run(["cc", "-O1", "-w", "-I", str(FW), "-o", str(cls.exe), str(d / "t.c"), str(FW / "camplay_logic.c")], check=True)
        (d / "g.c").write_text('#include "camplay_logic.h"\n#include <stdio.h>\n#include <stdlib.h>\n'
                               "int main(int c, char **v) { puts(camplay_go(atoi(v[1]), atoi(v[2]), atoi(v[3]), atoi(v[4])) ? \"1\" : \"0\"); }\n")
        cls.go = d / "g"
        subprocess.run(["cc", "-Wall", "-Werror", "-I", str(FW), "-o", str(cls.go), str(d / "g.c"), str(FW / "camplay_logic.c")], check=True)

    def save(self, req=140, frame=210, made=0, old=0, cut=0):
        with tempfile.TemporaryDirectory() as d:
            r = subprocess.run([self.exe, *map(str, (req, frame, made, old, cut))], check=True, capture_output=True, text=True, timeout=10, cwd=d)
        return [int(x) for x in r.stdout.split()]

    def test_the_whole_clip_in_one_request(self):
        asks, n, _, ms = self.save()
        self.assertEqual((asks, n), (1, 25))
        self.assertLess(ms, 6000)          # 8750 with a request a frame

    def test_an_older_mac_still_gives_it_a_frame_at_a_time(self):
        asks, n, *_ = self.save(old=1)
        self.assertEqual((asks, n), (26, 25))   # (the last is its "no such frame")

    def test_a_still_before_its_clip(self):   # made 4 s later: fetched then, not after cam_alert's 8 s
        asks, n, notes, ms = self.save(made=4000)
        self.assertEqual(n, 25)
        self.assertLess(ms, 4000 + 1300 + 25 * 210 + 200)
        self.assertEqual(notes, 2)   # begins once, and saved
        self.assertIn("camplay_cache_later();", (FW / "watch.c").read_text())

    def test_never_made(self):
        asks, n, _, ms = self.save(made=10 ** 8)
        self.assertEqual(n, -1)
        self.assertLess(ms, 23000)
        self.assertLess(asks, 21)

    def test_cut_short_goes_on_from_there(self):
        self.assertEqual(self.save(cut=9)[:2], [2, 25])

    def first_round(self, per, n=25):
        """(fps of the first round, when it starts) with a frame every `per` ms"""
        have = next(h for h in range(1, n + 1) if subprocess.run([self.go, str(h), str(n), str(h), str(h * per)], capture_output=True, text=True).stdout == "1\n")
        t0 = t = have * per
        for i in range(1, n):
            t = max(t + 150, (i + 1) * per)
        return (n - 1) * 1000 / (t - t0), t0

    def test_first_round_speed(self):
        fps, wait = self.first_round(235)   # 23.5 KB a frame at ~100 KB/s
        self.assertGreaterEqual(fps, 6)
        self.assertLess(wait, 3000)
        for per in (20, 100, 150, 400, 700):   # never held back past the cap by more than a frame
            self.assertLess(self.first_round(per)[1], 3000 + per)
        self.assertGreater(self.first_round(400)[0], 3)   # a slow Wi-Fi: no worse than it came
        self.assertEqual(self.first_round(140)[1], 140)   # a fast one: at once

    def test_it_starts_by_that_rule(self):
        self.assertIn("s_go && s_have > 0 && !strcmp(s_coming, id)", self.play)


if __name__ == "__main__":
    unittest.main()
