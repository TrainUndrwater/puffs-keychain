"""A spoken question is recorded in 64 KB pieces as you talk (ptt_rec.c). Until 20 Dec it was one buffer, PSRAM's largest
piece less 64 KB: with PSRAM in pieces (288 KB) a question was cut off after 7 s."""
import re, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
C = r"""
#include "ptt_rec.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#define RATE 16000
#define FRAME 320
static int room, live;
static void *take(size_t b) { assert(b == PTT_PIECE * 2); if (live >= room) return NULL; live++; return malloc(b); }
static void drop(void *p) { live--; free(p); }
static int16_t want(size_t i) { return (int16_t)(i * 2654435761u >> 13); }
static size_t record(ptt_rec_t *r, size_t from, size_t n, size_t frame)   // as the capture task: a frame at a time
{
    static int16_t f[8000]; size_t in = 0;
    for (size_t i = 0; i < n; i += frame) {
        size_t k = n - i < frame ? n - i : frame;
        for (size_t j = 0; j < k; j++) f[j] = want(from + i + j);
        in += ptt_rec_put(r, f, k, take);
    }
    return in;
}
static size_t sent(const ptt_rec_t *r, size_t at, size_t end)   // as talk.c: up to 4096 at a time
{
    while (at < end) {
        size_t n = end - at; const int16_t *b = ptt_rec_at(r, at, n > 4096 ? 4096 : n, &n);
        assert(b && n && n <= 4096);
        for (size_t j = 0; j < n; j++) assert(b[j] == want(at + j));
        at += n;
    }
    return at;
}
int main(void)
{
    static ptt_rec_t r; size_t run;
    ptt_rec_reset(&r, RATE * 60);
    assert(!ptt_rec_at(&r, 0, 4096, &run) && !run && !ptt_rec_at(NULL, 0, 1, &run) && !run);
    // low memory, 20 Dec 9:08 PM: no piece over 288 KB, but 600 KB in all: 15 s whole (it was cut at 7)
    room = 9;
    assert(ptt_rec_room(&r, take) && live == 1);
    assert(record(&r, 0, 5000, 5000) == 5000);             // the words before the press
    size_t at = 0;
    for (size_t i = 5000; i < RATE * 15; i += FRAME) {     // and sent while it records
        assert(record(&r, i, FRAME, FRAME) == FRAME);
        if (i % 7 == 0) at = sent(&r, at, atomic_load(&r.n));
    }
    assert(!r.full && live == 8);                          // only what was said
    sent(&r, 0, atomic_load(&r.n));                        // sent again after a broken upload: the same words
    // no room for more: it ends there, in order, never a hole, also when room comes back
    size_t n = atomic_load(&r.n);
    record(&r, n, RATE * 10, FRAME);
    assert(r.full && live == 9 && atomic_load(&r.n) == 9 * PTT_PIECE);
    room = 99;
    assert(record(&r, 0, FRAME, FRAME) == 0 && live == 9);
    sent(&r, 0, atomic_load(&r.n));
    // the next question reuses its pieces; the full minute, and no more
    ptt_rec_reset(&r, RATE * 60);
    assert(record(&r, 0, RATE * 70, FRAME) == RATE * 60 && !r.full);
    assert(sent(&r, 0, RATE * 60) == RATE * 60);
    ptt_rec_drop(&r, drop); ptt_rec_drop(&r, drop);
    assert(live == 0);
    ptt_rec_reset(&r, (size_t)-1);
    assert(r.max == (size_t)PTT_PIECE * PTT_PIECES);
    return 0;
}
"""


def read(n):
    return (FW / n).read_text()


def fn(src, head):
    s = src[src.index(head):]
    return s[:s.index("\n}\n")]


class QuestionInPieces(unittest.TestCase):
    def test_long_at_low_memory_and_the_same_words(self):
        with tempfile.TemporaryDirectory() as d:
            t = Path(d) / "t.c"
            t.write_text(C)
            subprocess.run(["cc", "-Wall", "-O1", "-fsanitize=address,undefined", "-I", str(FW), "-o", d + "/t", str(t),
                            str(FW / "ptt_rec.c")], check=True)
            subprocess.run([d + "/t"], check=True)

    def test_no_big_buffer(self):
        a = read("audio.c")
        self.assertIn('"ptt_rec.c"', read("CMakeLists.txt"))
        self.assertNotIn("heap_caps_malloc(PTT_MAX_SAMPLES", a)
        self.assertNotIn("malloc(", fn(a, "void audio_ptt_begin(void)"))   # its first piece, through ptt_rec_room
        self.assertIn("ptt_rec_put(q, mono, FRAME_SAMPLES, ptt_piece);", a)
        self.assertIn("bytes + PTT_SPARE", fn(a, "static void *ptt_piece(size_t bytes)"))
        m = int(re.search(r"PTT_PIECE  (\d+)", read("ptt_rec.h"))[1]) * int(re.search(r"PTT_PIECES (\d+)", read("ptt_rec.h"))[1])
        k = read("Kconfig.projbuild")
        sec = int(re.search(r"config PUFFS_TALK_MAX_SEC\n.*\n\s*default (\d+)", k)[1])
        self.assertGreaterEqual(m, 16000 * sec)

    def test_streams_from_the_pieces(self):
        t = read("talk.c")
        self.assertIn("ptt_rec_at(rec, sent, n > 4096 ? 4096 : n, &n);", t)
        self.assertIn("ok = buf && send_chunk(c, buf, n * sizeof(int16_t));", t)   # never a loop on nothing

    def test_given_back(self):
        talk = read("talk.c")
        done = talk[talk.index("\ndone:"):]
        self.assertLess(done.index("audio_ptt_release();"), done.index("app_post(EV_TALK_DONE"))
        self.assertIn("audio_ptt_drop(s_take);", done)
        main = read("main.c")
        self.assertIn("else audio_ptt_drop(rec);", main)
        self.assertEqual(main.count("audio_ptt_end(&n);"),
                         main.count("audio_ptt_end(&n);\n                    if (!talk_busy()) audio_ptt_release();"))
        self.assertIn("!atomic_load(&s_ptt_on)", fn(read("audio.c"), "void audio_ptt_release(void)"))   # never under the writer's feet

    def test_memory_is_logged(self):
        self.assertIn('use_log("ask: %u.%u s recorded%s, PSRAM', read("audio.c"))
        self.assertIn('use_log("music open: PSRAM', fn(read("music.c"), "void music_shown(void)"))
        self.assertIn('use_log("ota: fetching, PSRAM', fn(read("ota.c"), "static void pull_task(void *arg)"))


if __name__ == "__main__":
    unittest.main()
