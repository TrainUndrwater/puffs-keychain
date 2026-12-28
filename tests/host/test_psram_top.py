"""27 Dec 3:34-3:42 PM, six callsim rounds (callsim, Pals, Music, home) on 6debcb2e: PSRAM's largest 424, 328, 328,
244, 244, 228 KB, 180 on the Z's after, 544 only once the dot let the big Z and the face's read-ahead go. The maps
(psram map ...) showed the read-ahead's 32 KB blocks and the call's kept 128 + 32 KB buffers coming back, after each
free, at the bottom of the big free block while a few KB of small pieces took their old places. Now those pieces,
the last-resort block and the big Z come from the big block's top (psram_top_alloc): freed, they join it again;
taken again, they go back to the same end. The model: a TLSF-like heap (good fit, rounded asks, the front of the
block given, neighbours joined), the six rounds with small pieces from other tasks landing meanwhile, some for good."""
import pathlib, subprocess, tempfile, unittest

M = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


def rd(n):
    return (M / n).read_text()


MODEL = r'''
#include <assert.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>
#include "psram_top_logic.h"
#define KB 1024
/* the heap: blocks in address order, a 4-byte header before each (TLSF: an ask is rounded up to its list's start,
   the first list with a block that size or more gives one (lowest address here), its front is used and the rest
   stays free; freed blocks join their free neighbours) */
typedef struct { size_t a, n; int tag; } blk_t;   /* a: the data's address, n: its size; tag 0: free */
#define NB 4096
#define H PSRAM_TOP_HDR
static blk_t b[NB];
static int nb;
static int list_of(size_t n) { int fl = 0; while (n >> (fl + 1)) fl++; return fl * 32 + (fl > 5 ? (int)((n >> (fl - 5)) ^ 32) : 0); }
static size_t largest(void) { size_t m = 0; for (int i = 0; i < nb; i++) if (!b[i].tag && b[i].n > m) m = b[i].n; return m; }
static size_t freesz(void) { size_t m = 0; for (int i = 0; i < nb; i++) if (!b[i].tag) m += b[i].n; return m; }
static size_t take(size_t n, int tag) {   /* the address, or 0 */
    size_t need = psram_top_round((n + 3) & ~(size_t)3);
    int best = -1;
    for (int i = 0; i < nb; i++)
        if (!b[i].tag && b[i].n >= need && list_of(b[i].n) >= list_of(need) &&
            (best < 0 || list_of(b[i].n) < list_of(b[best].n))) best = i;
    if (best < 0) return 0;
    if (b[best].n >= need + H + 16) {
        memmove(b + best + 2, b + best + 1, (size_t)(nb - best - 1) * sizeof(blk_t));
        nb++;
        b[best + 1] = (blk_t){ b[best].a + need + H, b[best].n - need - H, 0 };
        b[best].n = need;
    }
    b[best].tag = tag;
    return b[best].a;
}
static void give_at(size_t a) {
    for (int i = 0; i < nb; i++) if (b[i].a == a && b[i].tag) {
        b[i].tag = 0;
        if (i + 1 < nb && !b[i + 1].tag) { b[i].n += b[i + 1].n + H; memmove(b + i + 1, b + i + 2, (size_t)(nb - i - 2) * sizeof(blk_t)); nb--; }
        if (i > 0 && !b[i - 1].tag) { b[i - 1].n += b[i].n + H; memmove(b + i, b + i + 1, (size_t)(nb - i - 1) * sizeof(blk_t)); nb--; }
        return;
    }
}
static void give(int tag) { for (int i = nb - 1; i >= 0; i--) if (b[i].tag == tag) give_at(b[i].a); }
static bool top;   /* the fix on */
static int fills, on_top;
static size_t top_take(size_t n, int tag) {   /* psram_top_alloc */
    if (!top) return take(n, tag);
    int hi = -1;   /* the walk: the highest free block that holds it */
    for (int i = 0; i < nb; i++) if (!b[i].tag && b[i].n >= psram_top_round(n + PSRAM_TOP_PAD)) hi = i;
    psram_top_plan_t pl = hi >= 0 ? psram_top_plan(b[hi].n, n) : (psram_top_plan_t){ 0, n };
    if (!pl.fill) return take(n, tag);
    assert(pl.ask >= n);
    size_t at = b[hi].a, end = at + b[hi].n, f = take(pl.fill, 99);
    fills++;
    size_t p = f == at ? take(pl.ask, tag) : 0;
    if (f) give_at(f);
    if (p && p > at && p < end) { on_top++; for (int i = 0; i < nb; i++) if (b[i].a == p) assert(end - (p + b[i].n) < 4 * KB); }
    return p ? p : take(n, tag);
}
enum { T_BASE = 1, T_FRAME, T_GLASS, T_RES, T_RA, T_EARLY, T_CRING, T_SDP, T_CALL, T_OTHER, T_KEEPS, T_READ, T_PV,
       T_COVER, T_BIGZ, T_MIX };
static unsigned seed = 1;
static size_t small_kb(void) { seed = seed * 1103515245u + 12345u; return 1 + (seed >> 16) % 6; }
static bool res;
static void res_give(void) { give(T_RES); res = false; }
static void res_take(void) { if (!res && largest() >= 256 * KB) res = top_take(64 * KB, T_RES) != 0; }
/* ra_make. Now: the ring as one piece from the top, blocks 5 and 6 only if the largest piece stays 400 KB after them.
   Before: four blocks wherever they fit, two more if PSRAM's free total allowed */
static void ra_take(void) {
    if (top) {
        int n = 4;
        while (n < 6 && largest() >= (size_t)(n + 1) * 32 * KB + 400 * KB) n++;
        if (top_take((size_t)n * 32 * KB, T_RA)) return;
    }
    for (int i = 0; i < 4; i++) take(32 * KB, T_RA);
    for (int i = 4; i < 6 && !top; i++) if (freesz() >= 432 * KB) take(32 * KB, T_RA);
}
/* other tasks meanwhile: a small piece, one in leak_every kept for good (a style, a label, a cache entry) */
static int other_n;
static int leak_every;
static void other(void) { take(small_kb() * KB, ++other_n % leak_every ? T_OTHER : T_KEEPS); }
static void callsim(void) {   /* sim_task's order */
    res_give();
    top_take(128 * KB, T_EARLY); top_take(32 * KB, T_CRING); top_take(16 * KB + 1, T_SDP);
    size_t p[29]; int k = 0;
    p[k++] = take(17 * KB, T_CALL); p[k++] = take(17 * KB, T_CALL); p[k++] = take(32 * KB, T_CALL);
    for (int i = 0; i < 26; i++) { p[k++] = take(8 * KB, T_CALL); if (i % 3 == 0) other(); }
    for (int i = 0; i < k; i += 2) give_at(p[i]);
    other();
    for (int i = 1; i < k; i += 2) give_at(p[i]);
    give(T_OTHER);
}
static void pals(void) {   /* Faces opens: the kept buffers back at once, the read-ahead lent; three previews */
    give(T_EARLY); give(T_CRING); give(T_SDP); give(T_RA);
    for (int i = 0; i < 3; i++) { take(143 * KB, T_READ); take(143 * KB, T_PV); other(); take(44 * KB, T_PV); give(T_READ); }
    give(T_PV); give(T_OTHER);
    ra_take();
}
static void music(void) {
    for (int i = 0; i < 3; i++) { take(40 * KB, T_COVER); other(); }
    take(32 * KB, T_COVER);
    give(T_COVER); give(T_OTHER);
}
static size_t zzz(void) {   /* the Z's: the read-ahead goes (the cover's hold), the big Z comes; then awake again */
    give(T_RA);
    other();
    top_take(183 * 198 * 4, T_BIGZ);
    size_t lg = largest();
    give(T_BIGZ); give(T_OTHER);
    ra_take();
    return lg;
}
static void run(bool fix, int leaks, size_t lv[6], size_t zz[6]) {
    memset(b, 0, sizeof(b)); nb = 1; b[0] = (blk_t){ 4096, 3765 * KB - H, 0 };   /* (0: a failed ask) */
    top = fix; leak_every = leaks; seed = 1; other_n = 0; res = false; fills = on_top = 0;
    take(1250 * KB, T_BASE); take(424 * KB, T_FRAME); take(424 * KB, T_FRAME);
    /* the rest of boot (the maps: the read-ahead's U32s among U41 U152 U184 U108), then small pieces, a third gone */
    res_take();
    size_t sub[] = { 41, 152, 60, 184 };
    if (fix) ra_take();
    for (int i = 0; i < 4; i++) { if (!fix) take(32 * KB, T_RA); take(sub[i] * KB, T_GLASS); }
    for (int i = 0; i < 90; i++) take((1 + small_kb() % 3) * KB, T_MIX);
    for (int i = nb - 1, j = 0; i >= 0; i--) if (b[i].tag == T_MIX && j++ % 3 == 0) give_at(b[i].a);
    for (int r = 0; r < 6; r++) {
        callsim(); pals(); music(); callsim();
        give(T_EARLY); give(T_CRING); give(T_SDP);   /* the grace over */
        res_take();
        lv[r] = largest();
        zz[r] = zzz();
        if (getenv("MAP")) { for (int i = 0; i < nb; i++) if (b[i].n >= 16 * KB) printf(" %c%zu@%zu", b[i].tag ? 'U' : 'F', b[i].n / KB, b[i].a / KB); puts(""); }
        printf("%s round %d: free %zu largest %zu, on the Z's %zu KB\n", fix ? "top" : "old", r + 1, freesz() / KB, lv[r] / KB, zz[r] / KB);
    }
}
static size_t spread(const size_t *v, int from) {
    size_t mx = 0, mn = (size_t)-1;
    for (int r = from; r < 6; r++) { if (v[r] > mx) mx = v[r]; if (v[r] < mn) mn = v[r]; }
    return mx - mn;
}
int main(void) {
    size_t lo[6], zo[6], ln[6], zn[6];
    /* nothing kept for good by others: level from the first round, never under the old way */
    run(false, 1 << 30, lo, zo);
    run(true, 1 << 30, ln, zn);
    assert(spread(ln, 0) <= 32 * KB && ln[5] >= lo[5]);
    assert(on_top * 10 >= fills * 9);
    /* one small piece in 32 kept for good: the old way creeps; now level after the first round, 96 KB more at the end */
    run(false, 32, lo, zo);
    run(true, 32, ln, zn);
    printf("leaks: old %zu -> %zu KB, now %zu -> %zu KB (rounds 2-6 within %zu KB)\n", lo[0] / KB, lo[5] / KB, ln[0] / KB,
           ln[5] / KB, spread(ln, 1) / KB);
    assert(lo[0] - lo[5] > 128 * KB);
    assert(spread(ln, 1) <= 32 * KB && ln[5] >= lo[5] + 96 * KB);
    assert(zn[5] >= zo[5] + 128 * KB);   /* on the Z's too */
    puts("ok");
    return 0;
}
'''

ROUND = r'''
#include <assert.h>
#include <stdio.h>
#include "psram_top_logic.h"
#define KB 1024
static int list_of(size_t n) { int fl = 0; while (n >> (fl + 1)) fl++; return fl * 32 + (int)((n >> (fl - 5)) ^ 32); }
int main(void) {
    /* every block from 40 KB to 4 MB, every piece the callers ask, every header the heap may add: the filler (rounded
       as the heap does) still finds that block, the piece's ask fits what's left and leaves at most a rounding's
       worth (1/32) above it */
    size_t pieces[] = { 16 * KB + 1, 32 * KB, 64 * KB, 128 * KB, 183 * 198 * 4 };
    int tried = 0;
    for (size_t L = 40 * KB; L <= 4096 * KB; L += 4 * 97) for (int k = 0; k < 5; k++) {
        size_t n = pieces[k];
        psram_top_plan_t pl = psram_top_plan(L, n);
        assert(pl.ask >= n);
        if (L < psram_top_round(n + PSRAM_TOP_PAD) + PSRAM_TOP_SPARE) { assert(!pl.fill && pl.ask == n); continue; }
        assert(pl.fill);
        tried++;
        for (size_t extra = 0; extra <= PSRAM_TOP_PAD; extra += 4) {
            size_t fr = psram_top_round(pl.fill + extra), tail = L - fr - PSRAM_TOP_HDR, pr = psram_top_round(pl.ask + extra);
            assert(fr <= L && list_of(fr) <= list_of(L));
            assert(pr <= tail && list_of(pr) <= list_of(tail));
            assert(tail - pr <= tail / 32 + PSRAM_TOP_PAD);
        }
    }
    printf("%d ok\n", tried);
    puts("ok");
    return 0;
}
'''


def build(d, src, *files):
    c, exe = pathlib.Path(d) / "t.c", pathlib.Path(d) / "t"
    c.write_text(src)
    subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-I", str(M), str(c),
                    *[str(M / f) for f in files], "-o", str(exe)], check=True)
    return subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.strip()


class Model(unittest.TestCase):
    def test_six_rounds_level(self):
        with tempfile.TemporaryDirectory() as d:
            out = build(d, MODEL, "psram_top_logic.c")
            self.assertEqual(out.splitlines()[-1], "ok", out)

    def test_filler_always_fits(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(build(d, ROUND, "psram_top_logic.c").splitlines()[-1], "ok")


class Presence(unittest.TestCase):
    def test_pieces_from_the_top(self):
        sp = rd("sprites.c")
        self.assertIn("(s_ra_one = psram_top_alloc((size_t)n * RA_BLOCK))", sp)   # the ring as one piece
        self.assertIn("lg >= (size_t)(n + 1) * RA_BLOCK + RA_SPARE_KB * 1024", sp)   # 5 and 6: the largest piece
        self.assertIn("heap_caps_free(s_ra_one)", sp)
        live = rd("live.c")
        self.assertEqual(live.count("early_keep = psram_top_alloc(LIVE_EARLY_CAP * sizeof(int16_t));"), 3)
        self.assertEqual(live.count("ring_keep = psram_top_alloc(RING * sizeof(int16_t));"), 2)
        self.assertEqual(live.count("sdp_keep = psram_top_alloc(LIVE_SDP_MAX + 1);"), 2)
        self.assertIn("psram_top_alloc(MEM_RESCUE_KB * 1024)", rd("mem_rescue.c"))
        self.assertIn("s_big_z_px = psram_top_alloc(bytes);", rd("avatar.c"))
        for f in ("sprites.c", "live.c", "mem_rescue.c", "avatar.c"):
            self.assertIn('#include "psram_top.h"', rd(f), f)

    def test_filler_miss_is_not_a_failure(self):
        self.assertIn("psram_top_filling()) return;", rd("mem_rescue.c"))
        top = rd("psram_top.c")
        for inc in ('"esp_heap_caps.h"', '"freertos/FreeRTOS.h"', '"freertos/task.h"', "<stdatomic.h>"):
            self.assertIn("#include " + inc, top)
        self.assertIn('"psram_top.c" "psram_top_logic.c"', rd("CMakeLists.txt"))


if __name__ == "__main__":
    unittest.main()
