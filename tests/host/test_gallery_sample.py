"""The talk practice's own drawings: while it runs the Gallery's grid shows those two and none of the real ones; nothing
else ever lists them; and one a restart left behind is never listed and is cleared. gallery.c's own functions."""
import subprocess
import tempfile
import unittest
from pathlib import Path

import lvgl_host as H

FW = H.FW
G = (FW / "gallery.c").read_text()
PROG = r'''
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "gallery_logic.h"
#define GDIR "gallery"
#define ROOT_OF "%s"
#define DRAW_ANIM_GIF "src.gif"
typedef struct { uint32_t id; int64_t at; char name[96]; bool anim; } gitem_t;
static gitem_t s_items[GALLERY_MAX + 2]; static int s_n; static bool s_sample, s_indexed = true, s_on = true, s_seen_open; static int s_grid = 1;
static uint32_t s_seen_id = 3, s_seen_call; static int64_t s_seen_us; static uint32_t s_tile_id[GALLERY_MAX]; static int s_tiles;
static bool storage_ready(void) { return true; } static void lock(void) {} static void unlock(void) {} static void build_index(void) {} static void view_close(void) {}
static void bsp_display_lock(int t) {} static void bsp_display_unlock(void) {} static void draw_anim_remove(const char *p) { char c[90]; snprintf(c, 90, "%s/src.gif", p); unlink(c); rmdir(p); }
static void path(char *p, size_t n, uint32_t id, const char *ext) { snprintf(p, n, ROOT_OF "/%08u%s", gallery_folder(id), (unsigned)id, ext); }
@@CODE@@
static void make_tiles(void) { @@TILES@@ s_tiles = n; }
static void say(const char *w) { uint32_t g[GALLERY_MAX]; int n = gallery_ids(g, GALLERY_MAX); printf("%s tiles %d first %u ids %d first %u last %u seen %u call %u\n", w, s_tiles, (unsigned)s_tile_id[0], n, (unsigned)g[0], (unsigned)g[n - 1], (unsigned)s_seen_id, (unsigned)s_seen_call); }
int main(void)
{
    for (s_n = 0; s_n < GALLERY_MAX; s_n++) s_items[s_n].id = 1000 - s_n;   // a full Gallery
    make_tiles(); say("before"); printf("early %d\n", gallery_sample(true));
    mkdir("practice", 0755); mkdir("practice/a99999998", 0755);
    for (int i = 0; i < 3; i++) { FILE *f = fopen(i == 0 ? "practice/99999999.jpg" : i == 1 ? "practice/99999998.jpg" : "practice/a99999998/src.gif", "w"); fputs("x", f); fclose(f); }
    printf("on %d\n", gallery_sample(true)); s_seen_id = s_seen_call = 99999999; say("during");
    gallery_sample(false); say("after"); struct stat st; printf("left %d %d\n", stat("practice/99999999.jpg", &st) == 0, stat("practice/a99999998", &st) == 0);
    printf("listed %ld %ld\n", gallery_id_of("99999999.jpg", ".jpg"), gallery_id_of("00000012.jpg", ".jpg"));
    return 0;
}
'''


class Sample(unittest.TestCase):
    def test_alone_then_gone(self):
        make = H.func(G, "static void make_tiles(void)\n{")
        tiles = make[make.index("    int n = 0;"):make.index("    unlock();")]
        code = "".join(H.func(G, f) for f in ("static void sample_files_gone(void)", "bool gallery_file(", "int gallery_ids("))
        with tempfile.TemporaryDirectory() as d:
            Path(d, "t.c").write_text(PROG.replace("@@CODE@@", code + "static void make_tiles(void);\n" + H.func(G, "bool gallery_sample(bool on)")).replace("@@TILES@@", tiles))
            subprocess.run(["cc", "-w", "-fsanitize=address,undefined", f"-I{FW}", "t.c", str(FW / "gallery_logic.c"), "-lm", "-o", "t"], cwd=d, check=True)
            o = subprocess.run(["./t"], cwd=d, check=True, capture_output=True, text=True).stdout.splitlines()
        full = "ids 240 first 1000 last 761 seen"
        self.assertEqual(o, [f"before tiles 240 first 1000 {full} 3 call 0", "early 0", "on 1",
                             f"during tiles 2 first 99999999 {full} 99999999 call 99999999",
                             f"after tiles 240 first 1000 {full} 3 call 0", "left 0 0", "listed -1 12"])

    def test_its_files_are_in_a_folder_of_their_own(self):   # and gone by exact name, never by what's in a folder
        d = (FW / "draw.c").read_text()
        self.assertNotIn('puffs/gallery/%08u.jpg", (unsigned)GALLERY_SAMPLE', d)
        self.assertEqual(d.count('PRACDIR "/'), 5)
        self.assertNotIn("readdir", H.func(G, "static void sample_files_gone(void)") + H.func(d, "bool draw_practice(bool on)"))

    def test_the_familys_are_counted_before_and_after(self):
        t = H.func((FW / "gallery_talk.c").read_text(), "static void practice_task(void *arg)")
        self.assertLess(t.index('family_count("before");'), t.index("draw_practice(true)"))
        self.assertGreater(t.index('family_count("after");'), t.rindex("gallery_sample(false);"))

    def test_a_restart_midway_is_cleared(self):
        self.assertIn("sample_files_gone();", H.func(G, "static void build_index(void)\n{"))
        self.assertIn("gallery_sample_id(s_items[i].id)", H.func(G, "struct cJSON *gallery_list(int most)\n{"))


if __name__ == "__main__":
    unittest.main()
