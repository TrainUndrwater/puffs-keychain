"""27 Dec, callsims on 6dc73d45: PSRAM 484/368 KB free/largest before the first, 307/240 after each: the call kept its
three buffers (~176 KB) for good. Then Pals' 270/210/150 px previews all found no room, Alerts' list was skipped,
the last-resort block stayed out the whole run, and the face's fade still asked for 288800 B and failed. Now: the
buffers go back LIVE_KEEP_GRACE_MS after a call (kept for a quick redial), at once when Faces opens, and are taken
again largest first; the reserve comes back after 30 s calm; the fade asks only when it fits; a 270 px preview waits
for the face's read-ahead to go."""
import ctypes, os, pathlib, subprocess, tempfile, unittest

M = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


def rd(n):
    return (M / n).read_text()


def body(src, head):
    b = src[src.index(head):]
    return b[:b.index("\n}\n")]


MODEL = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "live_gate_logic.h"
#include "mem_rescue_logic.h"
#define KB 1024
/* PSRAM in 1 KB units, first fit (as the heap's) */
#define AR 1170
static signed char ar[AR];
static int take(int kb, int tag) {
    for (int i = 0; i + kb <= AR; i++) {
        int j = 0; while (j < kb && !ar[i + j]) j++;
        if (j == kb) { memset(ar + i, tag, (size_t)kb); return i; }
        i += j;
    }
    return -1;
}
static void give(int tag) { for (int i = 0; i < AR; i++) if (ar[i] == tag) ar[i] = 0; }
static size_t ar_free(void) { size_t n = 0; for (int i = 0; i < AR; i++) n += !ar[i]; return n * KB; }
static size_t ar_largest(void) {
    size_t best = 0, run = 0;
    for (int i = 0; i < AR; i++) { run = ar[i] ? 0 : run + 1; if (run > best) best = run; }
    return best * KB;
}
enum { T_BASE = 1, T_RA, T_GLASS, T_RES, T_EARLY, T_CRING, T_SDP, T_CALL, T_FACE, T_KEEP, T_PV, T_TMP };
static bool early, cring, sdp, ra, res;
static int64_t now, ended;
static mem_retake_t calm = { -1 };
static void ra_take(void) { if (!ra) { for (int i = 0; i < 5; i++) take(32, T_RA); ra = true; } }
/* the rescue task's look, every 2 s for ms */
static void idle(int ms, bool giveback) {
    for (int t = 0; t < ms; t += 2000) {
        now += 2000;
        if (giveback && live_keep_due(ended, now)) { give(T_EARLY); give(T_CRING); give(T_SDP); early = cring = sdp = false; ended = 0; }
        if (mem_retake_due(&calm, now, res, false, ar_largest()) && take(64, T_RES) >= 0) res = true;
    }
}
/* one callsim, in sim_task's order */
static live_gate_t callsim(int n) {
    give(T_RES); res = false;                                  /* live_sim_start: mem_rescue_give */
    ended = 0;
    if (!early) early = take(128, T_EARLY) >= 0;
    size_t need = live_gate_block(early, cring, sdp, 32 * KB, 16 * KB + 1);
    bool face_gone = false; live_gate_t d;
    for (int step = 0;; step++) {
        live_gate_in_t g = { .free = ar_free(), .largest = ar_largest(), .need_block = need, .warm_freed = step > 0,
                             .face_freed = face_gone, .since_free_ms = step > 1 ? LIVE_GATE_RETRY_MS : 0 };
        d = live_gate(&g);
        if (d == LIVE_GATE_FREE_WARM) continue;
        if (d == LIVE_GATE_FREE_FACE) { give(T_RA); ra = false; face_gone = true; continue; }
        if (d == LIVE_GATE_WAIT) continue;
        break;
    }
    if (d == LIVE_GATE_GO) {
        if (!early) early = take(128, T_EARLY) >= 0;           /* largest first */
        if (!cring) cring = take(32, T_CRING) >= 0;
        if (!sdp) sdp = take(17, T_SDP) >= 0;
        take(17, T_CALL); take(17, T_CALL); take(32, T_CALL);
        for (int i = 0; i < 26; i++) { take(8, T_CALL); if (i % 4 == 0) take(12 + (i + n) % 5 * 4, T_FACE); }
        give(T_CALL);
        give(T_KEEP);
        int last = -1;                                          /* one piece of the face's left (a still, a snapshot) */
        for (int i = 0; i < AR; i++) if (ar[i] == T_FACE) last = i;
        give(T_FACE);
        if (last >= 0) ar[last] = T_KEEP;
    }
    ra_take();                                                  /* face_back(true) */
    ended = now > 0 ? now : 1;
    return d;
}
/* Pals opens: the kept buffers back (no grace), the read-ahead lent; the middle pal then its two neighbours, each its
   preview read (143 KB), its 270 px copy (143 KB) and its 150 px side (44 KB), the read freed after. Returns the 270s
   that fit */
static int pals_open(bool giveback) {
    if (giveback) { give(T_EARLY); give(T_CRING); give(T_SDP); early = cring = sdp = false; ended = 0; }
    give(T_RA); ra = false;
    int fit = 0;
    for (int k = 0; k < 3; k++) {
        if (take(143, T_TMP) < 0) continue;
        fit += take(143, T_PV) >= 0;
        take(44, T_PV);
        give(T_TMP);
    }
    return fit;
}
static int day(bool giveback, int gap_ms, size_t *lg_after) {
    memset(ar, 0, sizeof(ar));
    early = cring = sdp = ra = res = false; now = 0; ended = 0; calm.calm_since = -1;
    take(400, T_BASE); res = take(64, T_RES) >= 0; ra_take(); take(60, T_GLASS);
    printf("%s boot: free %zu largest %zu\n", giveback ? "now" : "old", ar_free() / KB, ar_largest() / KB);
    for (int n = 0; n < 3; n++) {
        live_gate_t d = callsim(n);
        assert(d == LIVE_GATE_GO);
        idle(gap_ms, giveback);
        printf("  callsim %d +%d s: free %zu largest %zu reserve %d\n", n + 1, gap_ms / 1000, ar_free() / KB, ar_largest() / KB, res);
    }
    *lg_after = ar_largest();
    int ok = pals_open(giveback);
    printf("  pals: %d of 3 at 270 px, free %zu largest %zu\n", ok, ar_free() / KB, ar_largest() / KB);
    give(T_PV); ra_take();
    return ok;
}
int main(void) {
    size_t lg_old, lg_now, lg_quick;
    int old = day(false, 40000, &lg_old), now_fit = day(true, 40000, &lg_now);
    printf("model: old %d, now %d\n", old, now_fit);
    assert(now_fit >= 2 && now_fit > old);   /* the middle pal and a neighbour at 270 px */
    assert(lg_now >= 448 * KB && lg_now > lg_old + 128 * KB);   /* the ~176 KB back in one piece */
    assert(res);   /* the reserve back after 30 s calm */
    /* quick redials (5 s apart): kept through the grace, every callsim still goes; Pals opened right after frees them */
    assert(day(true, 5000, &lg_quick) >= 2 && lg_quick < lg_now);
    puts("ok");
    return 0;
}
'''

RETAKE = r'''
#include <assert.h>
#include <stdio.h>
#include "mem_rescue_logic.h"
#define KB 1024
int main(void) {
    mem_retake_t s = { -1 };
    size_t big = MEM_RESCUE_RETAKE_KB * KB, small = big - KB;
    /* largest >= 256 KB: back once it has been so for 30 s, not before */
    int64_t t = 1000;
    for (; t < 1000 + MEM_RESCUE_HOLD_MS; t += 2000) assert(!mem_retake_due(&s, t, false, false, big));
    assert(mem_retake_due(&s, t, false, false, big));
    /* a dip under 256 KB, a failure, a call or an install restarts the 30 s */
    for (int why = 0; why < 2; why++) {
        s.calm_since = -1;
        t = 0;
        for (int k = 0; k < 14; k++, t += 2000) assert(!mem_retake_due(&s, t, false, false, big));
        assert(!mem_retake_due(&s, t, false, why == 1, why == 0 ? small : big));
        t += 2000;
        for (int k = 0; k < 15; k++, t += 2000) assert(!mem_retake_due(&s, t, false, false, big));
        assert(mem_retake_due(&s, t, false, false, big));
    }
    /* held: never asked again */
    assert(!mem_retake_due(&s, t + 60000, true, false, big));
    puts("ok");
    return 0;
}
'''

# bigbuf.c on the Mac: an allocation bigger than the heap's largest piece fails and is counted (as the hook sees it)
STUBS = {
    "esp_heap_caps.h": "#pragma once\n#include <stdlib.h>\n#define MALLOC_CAP_SPIRAM 1\n"
                       "extern int t_allocs, t_failed;\nextern size_t t_largest;\n"
                       "static inline void *heap_caps_aligned_alloc(size_t a, size_t n, int c) { (void)c; t_allocs++;"
                       " if (n > t_largest) { t_failed++; return NULL; } return aligned_alloc(a, (n + a - 1) / a * a); }\n"
                       "static inline void heap_caps_free(void *p) { free(p); }\n"
                       "static inline size_t heap_caps_get_free_size(int c) { (void)c; return t_largest; }\n"
                       "static inline size_t heap_caps_get_largest_free_block(int c) { (void)c; return t_largest; }\n",
    "esp_timer.h": "#pragma once\n#include <stdint.h>\nstatic inline int64_t esp_timer_get_time(void) { return 0; }\n",
    "sys/lock.h": "#pragma once\ntypedef int _lock_t;\nstatic inline void _lock_acquire(_lock_t *l) { (void)l; }\n"
                  "static inline void _lock_release(_lock_t *l) { (void)l; }\n",
}
GLUE = "#include <stddef.h>\nsize_t t_largest = 4 * 1024 * 1024;\nint t_allocs, t_failed;\nvoid use_log(const char *fmt, ...) { (void)fmt; }\n"   # bigbuf.c's freed-by line (28 Dec)
FADE = 380 * 380 * 2   # 288800 B


def build(d, src, *files):
    c, exe = pathlib.Path(d) / "t.c", pathlib.Path(d) / "t"
    c.write_text(src)
    subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-I", str(M), str(c),
                    *[str(M / f) for f in files], "-o", str(exe)], check=True)
    return subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.strip()


class Model(unittest.TestCase):
    def test_three_callsims_then_pals(self):
        with tempfile.TemporaryDirectory() as d:
            out = build(d, MODEL, "live_gate_logic.c", "mem_rescue_logic.c")
            self.assertEqual(out.splitlines()[-1], "ok", out)

    def test_reserve_back_after_30_s(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(build(d, RETAKE, "mem_rescue_logic.c"), "ok")


class KeptBuffersGoBack(unittest.TestCase):
    def test_grace_and_wiring(self):
        live, h = rd("live.c"), rd("live_gate_logic.h")
        self.assertIn("#define LIVE_KEEP_GRACE_MS 20000", h)
        for head in ("static void live_task(void *arg)", "static void sim_task(void *arg)"):
            t = live[live.index(head):]
            t = t[:t.index("vTaskDeleteWithCaps(NULL);")]
            self.assertLess(t.index("keep_ended();"), t.rindex("atomic_store(&s_busy, false);"))
            self.assertLess(t.index("ring_keep = psram_top_alloc"), t.index("sdp_keep = psram_top_alloc"))   # largest first
            self.assertLess(t.index("early_keep = psram_top_alloc"), t.index("ring_keep = psram_top_alloc"))
        for head in ("bool live_start(const char *voice, const char *from, const char *about)", "bool live_sim_start(void)",
                     "bool live_keep_free(void)"):
            b = body(live, head)
            self.assertLess(b.index("atomic_exchange(&s_busy, true)"), b.index("atomic_store(&s_keep_end, 0);"))
        tick = body(live, "void live_keep_tick(void)")
        self.assertIn("live_keep_due(atomic_load(&s_keep_end), now_ms())", tick)
        self.assertIn("live_keep_free()", tick)
        self.assertLess(len("live keep: the call's buffers back after 20 s; PSRAM free 9999 largest 9999 KB"), 112)
        self.assertIn("live_keep_tick();", body(rd("mem_rescue.c"), "static void rescue_task(void *arg)"))
        lh = rd("live.h")
        self.assertIn("void live_keep_tick(void);", lh)
        self.assertIn("static inline void live_keep_tick(void) {}", lh)

    def test_faces_opening_frees_them_at_once(self):
        o = body(rd("nav.c"), "static void open_pals(void)\n{")
        self.assertLess(o.index("sprites_lend_stills(true);"), o.index("if (live_keep_free())"))
        self.assertLess(o.index("if (live_keep_free())"), o.index("pals_show();"))

    def test_preview_waits_for_the_read_ahead(self):
        nav = rd("nav.c")
        t = body(nav, "static void pal_prep_task(void *arg)")
        w = t[t.index("for (int t = 0; !res && pal_wanted(job.i)"):t.index("if (!res) full = pal_preview(job.dir, &side);")]   # (27 Dec: not for one read into the kept block)
        for s in ("heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < (size_t)PAL_BIG * PAL_BIG * 2",
                  "sprites_poke();", "PAL_RA_WAIT_MS / 20", "pal_wanted(job.i)"):
            self.assertIn(s, w)
        self.assertIn("#define PAL_RA_WAIT_MS 400", nav)
        self.assertIn("if ((s_lend || s_ra_drop) && s_ra[0]) {", rd("sprites.c"))   # the player lets it go while lent


class Reserve(unittest.TestCase):
    def test_wired(self):
        t = body(rd("mem_rescue.c"), "static void rescue_task(void *arg)")
        self.assertIn("mem_retake_due(&calm, t, atomic_load(&s_res) != NULL, failed || live_busy() || ota_pulling(), lg)", t)
        self.assertIn('"psram reserve: back (%u KB); PSRAM free %u largest %u KB"', t)
        self.assertIn('"mem_rescue_logic.c"', rd("CMakeLists.txt"))
        self.assertIn('#include "mem_rescue_logic.h"', rd("mem_rescue.c"))


class FadeNeverTripsTheRescue(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = tempfile.TemporaryDirectory()
        for name, text in STUBS.items():
            p = pathlib.Path(cls.d.name, "inc", name)
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text(text)
        glue = pathlib.Path(cls.d.name, "glue.c")
        glue.write_text(GLUE)
        so = os.path.join(cls.d.name, "bb.so")
        subprocess.run(["cc", "-shared", "-fPIC", "-O0", "-I", os.path.join(cls.d.name, "inc"), "-I", str(M),
                        str(M / "bigbuf.c"), str(M / "bigbuf_logic.c"), str(glue), "-o", so], check=True)
        cls.bb = ctypes.CDLL(so)
        cls.bb.bigbuf_get.restype = ctypes.c_void_p
        cls.bb.bigbuf_get.argtypes = [ctypes.c_size_t, ctypes.c_bool]
        cls.bb.bigbuf_get_if_room.restype = ctypes.c_void_p
        cls.bb.bigbuf_get_if_room.argtypes = [ctypes.c_size_t, ctypes.c_size_t]
        cls.bb.bigbuf_drop.argtypes = [ctypes.c_void_p]
        cls.bb.bigbuf_fixed_init()

    @classmethod
    def tearDownClass(cls):
        cls.d.cleanup()

    def v(self, n):
        return ctypes.c_int.in_dll(self.bb, n)

    def test_fade(self):
        largest = ctypes.c_size_t.in_dll(self.bb, "t_largest")
        face = [self.bb.bigbuf_get(FADE, True) for _ in range(2)]   # the face's two frame blocks in use
        self.assertTrue(all(face))
        failed = self.v("t_failed").value
        for kb in (36, 128, 240, 300, 340):   # short of 288800 B + 64 KB: no block, and no allocation asked
            largest.value = kb * 1024
            allocs = self.v("t_allocs").value
            self.assertIsNone(self.bb.bigbuf_get_if_room(FADE, 64 * 1024))
            self.assertEqual(self.v("t_allocs").value, allocs)
        self.assertEqual(self.v("t_failed").value, failed)
        largest.value = 400 * 1024                                  # room: it comes, nothing fails
        p = self.bb.bigbuf_get_if_room(FADE, 64 * 1024)
        self.assertTrue(p)
        self.assertEqual(self.v("t_failed").value, failed)
        self.bb.bigbuf_drop(p)
        for f in face:
            self.bb.bigbuf_drop(f)
        largest.value = 4 * 1024 * 1024

    def test_sprites_asks_only_so(self):
        sp = rd("sprites.c")
        self.assertIn("if (!fade_from) fade_from = bigbuf_get_if_room((size_t)s_w * s_h * 2, 64 * 1024);", sp)
        self.assertNotIn("fade_from = bigbuf_get((size_t)", sp)
        self.assertIn("void *bigbuf_get_if_room(size_t n, size_t spare);", rd("bigbuf.h"))


if __name__ == "__main__":
    unittest.main()
