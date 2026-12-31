"""31 Dec: at a new song nothing reads the cover's pixels under the display lock: the worker hands its three colours over with
it. The cover doesn't change while the pages slide. inbox_put, take_song_pic and page_sliding run here as they are in music.c."""
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import lvgl_host as H

FW = H.FW
MUSIC = (FW / "music.c").read_text()
FN = [H.func(MUSIC, h) for h in ("static void cover_cols(", "static bool inbox_put(", "static bool page_sliding(", "static void take_song_pic(")]
TYPES = "\n".join(re.findall(r"^(?:enum \{ PIC_BRIDGE.*|typedef struct \{ char id\[16\]; uint32_t key.*|#define INBOX .*|static mpic_t s_inbox.*|#define BACK_PCT .*|#define ART_N .*)$", MUSIC, re.M))
SRC = r'''
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "music_logic.h"
#define PAGE_W 466
#define portMAX_DELAY 0
#define xSemaphoreTake(m, t) (HELD++)
#define xSemaphoreGive(m) (HELD--)
#define heap_caps_free free
static int HELD, READ_HELD, READS; static bool SPRING; static float s_off; static int s_cur;
static bool gp_spring_running(float *v) { (void)v; return SPRING; }
static uint32_t region(const uint16_t *px, int n, int a, int b, int c, int d, int pct)
{ READS++; if (HELD) READ_HELD++; return music_region_avg(px, n, a, b, c, d, pct); }
#define music_region_avg region
''' + TYPES + r'''
static uint32_t GOT[3]; static int SHOWN;
static void song_pic(mpic_t p) { SHOWN++; memcpy(GOT, p.col, sizeof GOT); free(p.px); }
''' + "\n".join(FN) + r'''
int main(void)
{
    uint16_t *px = malloc(ART_N * ART_N * 2);
    for (int y = 0; y < ART_N; y++) for (int x = 0; x < ART_N; x++) px[y * ART_N + x] = y >= ART_N / 2 ? 0x001F : x < ART_N / 2 ? 0xF800 : 0x07E0;
    inbox_put("a", 1, ART_N, px, false, PIC_CARD);
    int r = READS; take_song_pic();
    printf("shown %d reads %d later %d held %d cols %06x %06x %06x\n", SHOWN, r, READS - r, READ_HELD, (unsigned)GOT[0], (unsigned)GOT[1], (unsigned)GOT[2]);
    s_cur = 1; s_off = -466; printf("rest %d", page_sliding()); s_off = -470; printf(" dragged %d", page_sliding());
    s_off = -466; SPRING = true; printf(" spring %d\n", page_sliding());
    return 0;
}
'''


class CoverLock(unittest.TestCase):
    def test_colours_come_with_the_cover(self):
        with tempfile.TemporaryDirectory() as t:
            c, exe = Path(t) / "t.c", Path(t) / "t"
            c.write_text(SRC)
            subprocess.run(["cc", "-w", "-O1", f"-I{FW}", "-o", str(exe), str(c), str(FW / "music_logic.c"), "-lm"], check=True)
            out = subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout
        self.assertIn("shown 1 reads 3 later 0 held 0 cols a50000 00a500 0000a5", out)
        self.assertIn("rest 0 dragged 1 spring 1", out)

    def test_nothing_slow_under_the_lock(self):
        self.assertNotIn("music_region_avg(", H.func(MUSIC, "static void backdrop_tint("))
        self.assertIn("art_show(p.px, p.key, p.id, p.col);", H.func(MUSIC, "static void song_pic("))
        for f in ("static void art_show(", "static void take_song_pic(", "static void take_pics("):
            for slow in ("mem_map(", "fopen", "cover_decode", "jpg_decode", "cover_keep", "music_scale565"):
                self.assertNotIn(slow, H.func(MUSIC, f), (f, slow))
        t = H.func(MUSIC, "void music_tick(void)")
        self.assertIn("!page_sliding()) take_song_pic();", t)


if __name__ == "__main__":
    unittest.main()
