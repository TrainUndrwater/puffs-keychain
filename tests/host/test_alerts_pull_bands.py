"""29 Dec 10:51:44: after two talks PSRAM had 1105 KB free but its largest piece was 336 KB, so three Alerts pulls found no
room for their one 424 KB picture and drew the live list: 25-27 fps against 32-38. The picture is now taken in the fewest
bands that fit; one piece is asked for only when there is one (a failed ask set off the memory rescue)."""
import pathlib, re, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
W = (FW / "watch.c").read_text()


def func(sig):
    i = W.index(sig)
    return W[i:W.index("\n}\n", i) + 3]


def ui_shot(name):
    s = (FW / "ui_shot.c").read_text()
    i = s.index(name)
    return s[i:s.index("\n}\n", i) + 3]


STUB = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#define UI_SHOT_BANDS 8
#define UI_SHOT_PIECE_SLACK 1024
#define MALLOC_CAP_SPIRAM 0
#define PULL_FLOOR (320 * 1024)
static size_t piece[8]; static int np; static int whole_asks, failed, live;
static size_t heap_caps_get_largest_free_block(int c) { size_t m = 0; (void)c; for (int i = 0; i < np; i++) if (piece[i] > m) m = piece[i]; return m; }
static size_t heap_caps_get_free_size(int c) { size_t t = 0; (void)c; for (int i = 0; i < np; i++) t += piece[i]; return t; }
static void *heap_caps_aligned_alloc(int a, size_t n, int c) { (void)a; (void)c;
    for (int i = 0; i < np; i++) if (piece[i] >= n) { piece[i] -= n; live++; return malloc(1); }
    failed++; return NULL; }
static void heap_caps_free(void *p) { if (p) { live--; free(p); } }
static void bigbuf_room(size_t *f, size_t *l) { *f = heap_caps_get_free_size(0); *l = heap_caps_get_largest_free_block(0); }
static void *bigbuf_get(size_t n, bool z) { (void)z; whole_asks++; return heap_caps_aligned_alloc(16, n, 0); }
static uint16_t *s_pull_px, *s_pull_more[UI_SHOT_BANDS]; static int s_pull_n;
'''
MAIN = r'''
static void set(int n, const size_t *kb) { np = n; for (int i = 0; i < n; i++) piece[i] = kb[i] * 1024; whole_asks = failed = live = 0; s_pull_px = NULL; }
static void clear(void) { heap_caps_free(s_pull_px); s_pull_px = NULL; for (int i = 0; i < 8; i++) { heap_caps_free(s_pull_more[i]); s_pull_more[i] = NULL; } assert(live == 0); }
int main(void)
{
    set(1, (size_t[]){ 928 }); assert(pull_blocks() && s_pull_n == 1 && whole_asks == 1); clear();
    set(4, (size_t[]){ 336, 330, 300, 139 });                 /* 10:51:44 */
    assert(pull_blocks() && s_pull_n == 2 && !whole_asks && !failed && s_pull_px && s_pull_more[1]); clear();
    set(2, (size_t[]){ 336, 300 }); assert(!pull_blocks() && !s_pull_px && !failed); clear();   /* under the floor after it */
    set(6, (size_t[]){ 336, 200, 200, 200, 100, 69 });        /* the second band has no piece: all given back */
    assert(!pull_blocks() && !s_pull_px && !s_pull_more[1] && live == 0); clear();
    for (int n = 1; n <= UI_SHOT_BANDS; n++) {                /* every row in one band, within its bytes */
        int rows = (466 + n - 1) / n, at = 0;
        for (int b = 0; b < n; b++) { int h = 466 - b * rows < rows ? 466 - b * rows : rows; assert(h > 0 && (size_t)(466 * h * 2) <= ui_shot_band_bytes(466, 466, n)); at += h; }
        assert(at == 466);
    }
    puts("ok");
    return 0;
}
'''


class Bands(unittest.TestCase):
    def test_blocks(self):
        with tempfile.TemporaryDirectory() as d:
            c, exe = pathlib.Path(d) / "t.c", pathlib.Path(d) / "t"
            c.write_text(STUB + ui_shot("size_t ui_shot_band_bytes(") + ui_shot("int ui_shot_bands_for(") +
                         func("static bool pull_blocks(void)") + MAIN)
            subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", str(c), "-o", str(exe)], check=True)
            self.assertEqual(subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.strip(), "ok")

    def test_given_back(self):
        d = func("static void pull_pic_drop(bool back)")
        self.assertIn("heap_caps_free(s_pull_more[b]); s_pull_more[b] = NULL;", d)
        self.assertIn("if (s_pull_n > 1) heap_caps_free(s_pull_px);", d)
        self.assertTrue(re.search(r'"one picture in bands"', func("void watch_pull_begin(void)")))


if __name__ == "__main__":
    unittest.main()
