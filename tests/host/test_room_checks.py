"""27 Dec 16:56 freeze run: a camera clip took PSRAM to 99 KB and its still's 128 KB JPEG buffer was asked for 9 times
and failed; Gallery's file read (47 KB) failed 18 times and was logged "no file"; each failed ask gave away
mem_rescue's last-resort block. Now those asks look at PSRAM's largest piece first (psram_malloc_if_room), Gallery reads
the file first and decodes smaller when the two don't fit, the grow's full-screen picture is taken only with room, and
the last-resort block is taken before the face comes back after a restart."""
import pathlib, subprocess, tempfile, unittest

M = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


def rd(n):
    return (M / n).read_text()


ROOM = r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
#define MALLOC_CAP_SPIRAM 1
static size_t largest; static int asks, fails;
static size_t heap_caps_get_largest_free_block(int c) { (void)c; return largest; }
static void *heap_caps_malloc(size_t n, int c) { (void)c; asks++; if (n > largest) { fails++; return NULL; } return malloc(n); }
'''


class Room(unittest.TestCase):
    def test_no_failed_ask(self):
        top = rd("psram_top.c")
        i = top.index("void *psram_malloc_if_room(size_t n, size_t spare)")
        fn = top[i:top.index("\n}\n", i) + 3]
        src = ROOM + fn + r'''
int main(void) {
    largest = 99 * 1024;                       /* 16:56: PSRAM at 99 KB, the still's 128 KB asked 9 times */
    for (int i = 0; i < 9; i++) assert(psram_malloc_if_room(128 * 1024, 16 * 1024) == NULL);
    assert(fails == 0 && asks == 0);
    largest = 200 * 1024;
    void *p = psram_malloc_if_room(128 * 1024, 16 * 1024);
    assert(p && fails == 0);
    free(p);
    largest = 130 * 1024;                      /* fits but not with the spare: none */
    assert(!psram_malloc_if_room(128 * 1024, 16 * 1024) && fails == 0);
    puts("ok");
    return 0;
}
'''
        with tempfile.TemporaryDirectory() as d:
            c, exe = pathlib.Path(d) / "t.c", pathlib.Path(d) / "t"
            c.write_text(src)
            subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", str(c), "-o", str(exe)], check=True)
            self.assertEqual(subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.strip(), "ok")

    def test_presence(self):
        self.assertIn("void *psram_malloc_if_room(size_t n, size_t spare);", rd("psram_top.h"))
        w = rd("watch.c")
        self.assertIn("if (!jpg) jpg = psram_malloc_if_room(jcap, PSRAM_ROOM_SPARE);", w)
        self.assertNotIn("heap_caps_malloc(jcap, MALLOC_CAP_SPIRAM)", w)
        cp = rd("camplay.c")
        self.assertIn("if (heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) >= JPG_MAX + PSRAM_ROOM_SPARE) {", cp)   # room first (27 Dec: from the top)
        g = rd("gallery.c")
        self.assertIn("psram_malloc_if_room(len, PSRAM_ROOM_SPARE)", g)
        self.assertIn("if (px && !jpg && n == READ_NO_ROOM) {", g)
        self.assertIn('n == READ_NO_ROOM ? "no room for its file" : "no file"', g)
        self.assertIn("s_gbuf = bigbuf_get_if_room(466 * 466 * 2, PSRAM_ROOM_SPARE);", g)
        self.assertIn("if (s_gbuf) memset(s_gbuf, 0, 466 * 466 * 2);", g)
        for f in ("watch.c", "camplay.c", "gallery.c"):
            self.assertIn('#include "psram_top.h"', rd(f), f)

    def test_reserve_before_the_face(self):
        m = rd("main.c")
        self.assertEqual(m.count("mem_rescue_init();"), 1)
        self.assertLess(m.index("mem_rescue_init();"), m.index("avatar_init();"))
        self.assertLess(m.index("bigbuf_fixed_init();"), m.index("mem_rescue_init();"))


if __name__ == "__main__":
    unittest.main()
