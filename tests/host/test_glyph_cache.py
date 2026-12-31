"""perf/30fps (13 Dec): the letter cache's bookkeeping (firmware/main/glyph_cache_logic.c),
compiled for the host: what was added is found again intact, nothing is found that wasn't
added, a full table or store refuses politely, and a failed allocation is survived."""
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware/main"

C = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "glyph_cache_logic.h"
static int fail_after = -1, allocs;
static void *al(size_t n) { if (fail_after >= 0 && allocs >= fail_after) return NULL; allocs++; return malloc(n); }
int main(void)
{
    static int fonts[4];
    gc_t c = { .alloc = al };
    if (gc_find(&c, &fonts[0], 5)) return 1;                       // empty: nothing found, nothing allocated
    if (allocs) return 2;
    int kept = 0;
    for (int f = 0; f < 4; f++) for (uint32_t g = 1; g <= 300; g++) {
        size_t n = 40 + (g % 50) * 9;
        uint8_t *p = gc_add(&c, &fonts[f], g, n);
        if (!p) continue;
        if ((uintptr_t)p & 7) return 3;                             // aligned
        memset(p, (int)(f * 31 + g), n);
        kept++;
    }
    if (kept != c.count || kept > GC_SLOTS * 3 / 4 || kept < (GC_CHUNKS >= 8 ? 600 : 400)) return 4;   // (128 KB since 27 Dec: ~490)
    int found = 0;
    for (int f = 0; f < 4; f++) for (uint32_t g = 1; g <= 300; g++) {
        uint8_t *p = gc_find(&c, &fonts[f], g);
        if (!p) continue;
        size_t n = 40 + (g % 50) * 9;
        for (size_t i = 0; i < n; i++) if (p[i] != (uint8_t)(f * 31 + g)) return 5;   // intact, no overlap
        found++;
    }
    if (found != kept) return 6;
    if (gc_find(&c, &fonts[0], 9999) || gc_find(&c, &kept, 1)) return 7;
    if (gc_add(&c, &fonts[0], 1, 64)) return 8;                    // already kept: not twice
    if (gc_add(&c, &fonts[0], 7777, GC_CHUNK + 1)) return 9;       // too big for the store
    if (c.chunks > GC_CHUNKS) return 10;
    // a store that fills up: big letters until it refuses, never more than GC_CHUNKS chunks
    gc_t d = { .alloc = al };
    int big = 0;
    for (uint32_t g = 1; g < 700; g++) if (gc_add(&d, &fonts[1], g, 3000)) big++;
    if (d.chunks != GC_CHUNKS || big != GC_CHUNKS * (GC_CHUNK / 3000)) return 11;
    // out of memory: no table, then no chunk
    gc_t e = { .alloc = al };
    fail_after = allocs;
    if (gc_add(&e, &fonts[2], 1, 64) || gc_find(&e, &fonts[2], 1)) return 12;
    fail_after = allocs + 1;
    if (gc_add(&e, &fonts[2], 1, 64) || gc_find(&e, &fonts[2], 1) || e.count) return 13;
    printf("ok\n");
    return 0;
}
"""


class GlyphCache(unittest.TestCase):
    def test_logic(self):
        with tempfile.TemporaryDirectory() as d:
            src = Path(d) / "t.c"
            src.write_text(C)
            exe = Path(d) / "t"
            subprocess.run(["cc", "-O1", "-Wall", "-Werror", "-I", str(FW), "-o", str(exe), str(src), str(FW / "glyph_cache_logic.c")], check=True)
            out = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual((out.returncode, out.stdout.strip()), (0, "ok"))

    def test_hook(self):
        g = (FW / "glyph_cache.c").read_text()
        self.assertIn("__wrap_lv_font_get_bitmap_fmt_txt", g)
        self.assertIn("if (res != draw_buf) return res;", g)           # only LVGL's own filled buffer is copied
        self.assertIn("return psram_top_alloc(n);", g)                  # never internal RAM: every ask in it is PSRAM
        self.assertNotIn("MALLOC_CAP_INTERNAL", (FW / "psram_top.c").read_text())
        self.assertIn('"-Wl,--wrap=lv_font_get_bitmap_fmt_txt"', (FW / "CMakeLists.txt").read_text())


if __name__ == "__main__":
    unittest.main()
