"""31 Dec: a talk without the Mac went from 827 to 66 KB of free PSRAM (30 Dec). A talk short of room gets most of Faces' small pictures at its
start: never the three Faces opens on, never with Faces up, and they come back only after it, one at a time while nothing moves."""
import subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
N = (FW / "nav.c").read_text()
W = (FW / "watch.c").read_text()

HEAD = r"""
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define PALS_MAX 24
#define PAL_THUMB 80
#define MALLOC_CAP_SPIRAM 0
#define pdTRUE 1
#define strlcpy(d, s, n) snprintf(d, n, "%s", s)
#define use_log(...) ((void)0)
typedef struct lv_timer { int x; } lv_timer_t;
typedef struct { int i; bool thumb; char dir[24]; } pal_job_t;
static int PALS_N = 11, TIMERS, ASKED, LAST;
static char PAL_DIR[PALS_MAX][24], s_thumb_dir[PALS_MAX][24];
static uint16_t *s_thumb[PALS_MAX];
static int s_thumb_dsc[PALS_MAX];
static bool s_thumb_queued[PALS_MAX], s_pals_open, LIVE, STILL = true;
static size_t FREE = 1000 * 1024, LARGEST = 400 * 1024;
static void *s_pal_q;
static const char *FACE = "p0";
static const char *sprites_face(void) { return FACE; }
static size_t heap_caps_get_free_size(int c) { return FREE; }
static size_t heap_caps_get_largest_free_block(int c) { return LARGEST; }
static void heap_caps_free(void *p) { free(p); }
static void lv_image_cache_drop(const void *p) {}
#define PSRAM_ROOM_SPARE 16384
static bool KEPT; static int ROWS; static size_t ROWB;
static bool live_keep_held(void) { return KEPT; }
static void *psram_top_alloc(size_t n) { ROWS++; ROWB = n; return malloc(n); }
static bool live_busy(void) { return LIVE; } static bool talk_busy(void) { return false; } static bool nav_still(void) { return STILL; }
static void pals_scan(void) {} static void pal_q_make(void) {}
static lv_timer_t T;
static lv_timer_t *lv_timer_create(void (*cb)(lv_timer_t *), int ms, void *u) { TIMERS++; return &T; }
static void lv_timer_delete(lv_timer_t *t) { TIMERS--; }
static void make(int i);
static int xQueueSend(void *q, const pal_job_t *j, int w) { ASKED++; LAST = j->i; return 1; }
static int held(void) { int n = 0; for (int i = 0; i < PALS_MAX; i++) n += s_thumb[i] != NULL; return n; }
"""
MAIN = r"""
static void make(int i) { s_thumb_queued[i] = false; uint16_t *t = malloc(THUMB_BYTES); memset(t, i + 1, THUMB_BYTES); t = thumb_place(t); thumb_drop(i); s_thumb[i] = t; strcpy(s_thumb_dir[i], PAL_DIR[i]); }
static int rowed(void) { int n = 0; for (int i = 0; i < PALS_MAX; i++) n += s_thumb[i] && thumb_in_row(i); return n; }
#define OK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main(void)
{
    for (int i = 0; i < PALS_N; i++) { snprintf(PAL_DIR[i], 24, "p%d", i); make(i); }
    LIVE = true;
    FREE = TALK_GIVE_UNDER; nav_talk_give(); OK(held() == 11 && !TIMERS);        // room: nothing goes
    FREE = 827 * 1024;
    s_pals_open = true; nav_talk_give(); OK(held() == 11); s_pals_open = false;  // on the glass
    nav_talk_give();
    OK(held() == 3 && s_thumb[0] && s_thumb[1] && s_thumb[10] && TIMERS == 1);   // the face in use and its neighbours stay
    nav_talk_give(); OK(held() == 3 && TIMERS == 1);                             // asked again in the talk
    for (int k = 0; k < 20; k++) thumbs_back_cb(&T);
    OK(!ASKED);                                                                 // never during it
    LIVE = false; STILL = false; thumbs_back_cb(&T); OK(!ASKED);                 // nor while something moves
    STILL = true; LARGEST = 100 * 1024; thumbs_back_cb(&T); OK(!ASKED);          // nor without room
    LARGEST = 400 * 1024;
    KEPT = true; thumbs_back_cb(&T); OK(!ASKED && !ROWS); KEPT = false;          // nor while the call's kept buffers are at the top
    thumbs_back_cb(&T); OK(ASKED == 1 && LAST == 2);                             // one at a time
    OK(ROWS == 1 && ROWB == 8 * 12800);                                          // ...into one piece
    make(2);
    for (int k = 0; k < 7; k++) { thumbs_back_cb(&T); if (LAST != 5) make(LAST); else s_thumb_queued[5] = false; }   // one the card hasn't
    OK(ASKED == 8 && held() == 10 && rowed() == 7 && ROWS == 1);
    for (int i = 0; i < 11; i++) if (i != 5) OK(((uint8_t *)s_thumb[i])[0] == i + 1 && ((uint8_t *)s_thumb[i])[12799] == i + 1);
    thumbs_back_cb(&T); OK(ASKED == 8 && !TIMERS && !s_thumbs_back);             // done: no timer left
    make(5); FACE = "p10"; LIVE = true; nav_talk_give();
    OK(held() == 2 && s_thumb[10] && s_thumb[0] && !s_thumb_row);                // round the end; 9 was in the piece, which goes whole
    pal_thumbs_request(); OK(ASKED == 17 && ROWS == 2 && ROWB == 9 * 12800);     // Faces opened: all of them at once, one piece too
    make(3); nav_talk_give(); OK(!s_thumb_row && held() == 2);                   // a talk before they are all in
    make(4); OK(!thumb_in_row(4) && held() == 3);                                // one that comes after: its own
    for (int i = 0; i < 11; i++) thumb_drop(i);                                  // (the sanitizer: nothing left, nothing twice)
    LIVE = false; TIMERS = 0; s_thumbs_back = NULL; LIVE = true; ASKED = 0;
    pal_thumbs_boot(&T); OK(!ASKED && TIMERS == 1);                              // a talk in the first 20 s
    return 0;
}
"""


class TalkGive(unittest.TestCase):
    def test_given_and_back(self):
        a = N.index("static bool thumb_ok(int i)")
        b = N.index("#define THUMB_BYTES")
        code = N[b:N.index("static void pal_prep_task(void *arg)", b)] + N[a:N.index("static void pal_request(int i)", a)]
        with tempfile.TemporaryDirectory() as d:
            c = Path(d) / "t.c"
            c.write_text(HEAD + code + MAIN)
            r = subprocess.run(["cc", "-w", "-fsanitize=address,undefined", "-o", d + "/t", str(c)], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            r = subprocess.run([d + "/t"], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_only_a_talk_asks(self):
        w = W[W.index("void watch_warm_free(void)"):]
        self.assertIn("if (live_busy()) nav_talk_give();", w[:w.index("\n}\n")])
        self.assertEqual(sum(p.read_text().count("nav_talk_give()") for p in FW.glob("*.c")), 1)


if __name__ == "__main__":
    unittest.main()
