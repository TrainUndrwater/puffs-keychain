"""28 Dec: a piece taken from PSRAM's top held nearly all of the big block for a few microseconds, in three asks. Another
task's ask in that moment could fail, and the call's lowest free read 8 KB with 800 free. Now one step under the heap's
lock. Here on ESP-IDF's own heap, with a second thread asking all the while: the old way fails its asks, the new never
does, and the lowest free is what was really used."""
import pathlib, subprocess, tempfile, unittest

M = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
HEAP = pathlib.Path.home() / "esp/esp-idf/components/heap"

STUBS = {
    "sdkconfig.h": "#pragma once\n",
    "esp_rom_sys.h": "#pragma once\n#include <stdio.h>\n#define esp_rom_printf printf\n",
    "freertos/FreeRTOS.h": """#pragma once
#include <pthread.h>
typedef pthread_mutex_t portMUX_TYPE;
#define portENTER_CRITICAL_SAFE(m) pthread_mutex_lock(m)
#define portEXIT_CRITICAL_SAFE(m) pthread_mutex_unlock(m)
""",
}

T = r'''
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include "psram_top_take.h"
#define KB 1024
/* the heap's public names (aliases there, which macOS hasn't) */
void *multi_heap_malloc_impl(multi_heap_handle_t, size_t);
void multi_heap_free_impl(multi_heap_handle_t, void *);
void *multi_heap_realloc_impl(multi_heap_handle_t, void *, size_t);
multi_heap_handle_t multi_heap_register_impl(void *, size_t);
size_t multi_heap_get_allocated_size_impl(multi_heap_handle_t, void *);
size_t multi_heap_free_size_impl(multi_heap_handle_t);
size_t multi_heap_minimum_free_size_impl(multi_heap_handle_t);
void *multi_heap_malloc(multi_heap_handle_t a, size_t n) { return multi_heap_malloc_impl(a, n); }
void multi_heap_free(multi_heap_handle_t a, void *p) { multi_heap_free_impl(a, p); }
void *multi_heap_realloc(multi_heap_handle_t a, void *p, size_t n) { return multi_heap_realloc_impl(a, p, n); }
multi_heap_handle_t multi_heap_register(void *p, size_t n) { return multi_heap_register_impl(p, n); }
size_t multi_heap_get_allocated_size(multi_heap_handle_t a, void *p) { return multi_heap_get_allocated_size_impl(a, p); }
size_t multi_heap_free_size(multi_heap_handle_t a) { return multi_heap_free_size_impl(a); }
size_t multi_heap_minimum_free_size(multi_heap_handle_t a) { return multi_heap_minimum_free_size_impl(a); }
/* the heap checker's weak hooks (poisoning, off on Puffs) */
bool tlsf_check_hook(void *s, size_t n, bool f) { (void)s; (void)n; (void)f; return true; }
void block_absorb_post_hook(void *s, size_t n, bool f) { (void)s; (void)n; (void)f; }
static multi_heap_handle_t h;
static atomic_bool stop;
static atomic_uint missed, asked;
static void *other(void *a) {   /* the other core: 8 KB asked and freed, over and over */
    (void)a;
    while (!atomic_load(&stop)) {
        void *p = multi_heap_malloc(h, 8 * KB);
        atomic_fetch_add(&asked, 1);
        if (!p) atomic_fetch_add(&missed, 1);
        multi_heap_free(h, p);
    }
    return NULL;
}
typedef struct { uintptr_t at; size_t size; } big_t;
static bool look(void *b, size_t n, int used, void *u) {
    big_t *t = u;
    if (!used && n >= 65 * KB && (uintptr_t)b > t->at) { t->at = (uintptr_t)b; t->size = n; }
    return true;
}
static void *old_take(uintptr_t at, psram_top_plan_t *pl) {
    void *f = multi_heap_malloc(h, pl->fill);
    void *p = f && (uintptr_t)f >= at && (uintptr_t)f < at + PSRAM_TOP_PAD ? multi_heap_malloc(h, pl->ask) : NULL;
    sched_yield();   /* filler and piece both out: the other core asks now */
    multi_heap_free(h, f);
    return p;
}
static unsigned run(bool now, int rounds, unsigned *took) {
    pthread_t t;
    atomic_store(&stop, false); atomic_store(&missed, 0); atomic_store(&asked, 0);
    pthread_create(&t, NULL, other, NULL);
    while (atomic_load(&asked) < 100) sched_yield();
    *took = 0;
    for (int i = 0; i < rounds; i++) {
        big_t b = { 0 };
        multi_heap_walk(h, look, &b);
        psram_top_plan_t pl = psram_top_plan(b.size, 64 * KB);
        if (!pl.fill) continue;
        void *p = now ? psram_top_take(h, b.at, &pl, 64 * KB) : old_take(b.at, &pl);
        if (p) { (*took)++; multi_heap_free(h, p); }
    }
    atomic_store(&stop, true);
    pthread_join(t, NULL);
    return atomic_load(&missed);
}
int main(void) {
    static pthread_mutex_t m;
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a); pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE); pthread_mutex_init(&m, &a);
    size_t all = 3000 * KB;   /* (over 2 MB: an odd count of size classes sends this heap 4 bytes wrong in 64-bit) */
    h = multi_heap_register(aligned_alloc(4096, all), all);
    assert(h);
    multi_heap_set_lock(h, &m);
    /* alone: at the top, just its size, and the lowest free is the piece's cost, not the filler's */
    size_t free0 = multi_heap_free_size(h);
    multi_heap_reset_minimum_free_bytes(h);
    big_t b = { 0 };
    multi_heap_walk(h, look, &b);
    psram_top_plan_t pl = psram_top_plan(b.size, 64 * KB);
    assert(pl.fill > 1024 * KB);
    void *p = psram_top_take(h, b.at, &pl, 64 * KB);
    assert(p && (uintptr_t)p > b.at + b.size - 160 * KB);
    assert(multi_heap_get_allocated_size(h, p) < 66 * KB);
    assert(multi_heap_minimum_free_size(h) >= free0 - 66 * KB && multi_heap_minimum_free_size(h) == multi_heap_free_size(h));
    /* a lower low from before stays */
    void *big = multi_heap_malloc(h, 1000 * KB);
    size_t low = multi_heap_minimum_free_size(h);
    multi_heap_free(h, big); multi_heap_free(h, p);
    b = (big_t){ 0 };
    multi_heap_walk(h, look, &b);
    pl = psram_top_plan(b.size, 64 * KB);
    p = psram_top_take(h, b.at, &pl, 64 * KB);
    assert(p && multi_heap_minimum_free_size(h) == low);
    multi_heap_free(h, p);
    assert(multi_heap_free_size(h) == free0);
    /* with another thread asking */
    unsigned t0, t1, was = run(false, 20000, &t0), is = run(true, 20000, &t1);
    printf("missed: old %u (took %u), now %u (took %u)\n", was, t0, is, t1);
    assert(was > 0 && is == 0 && t1 > 1000);
    assert(multi_heap_check(h, true) && multi_heap_free_size(h) == free0);
    puts("ok");
    return 0;
}
'''


@unittest.skipUnless((HEAP / "multi_heap.c").exists(), "ESP-IDF not here")
class RealHeap(unittest.TestCase):
    def test_nobody_fails_and_the_low_is_true(self):
        with tempfile.TemporaryDirectory() as d:
            d = pathlib.Path(d)
            for n, s in STUBS.items():
                (d / n).parent.mkdir(exist_ok=True)
                (d / n).write_text(s)
            (d / "t.c").write_text(T)
            inc = [x for p in (d, M, HEAP, HEAP / "include", HEAP / "tlsf", HEAP / "tlsf/include") for x in ("-I", str(p))]
            cc = ["cc", "-O1", "-w", "-DMULTI_HEAP_FREERTOS", *inc]
            subprocess.run([*cc, "-DNOCLONE_ATTR=", "-D__attribute__(x)=", "-c", str(HEAP / "multi_heap.c"),
                            "-o", str(d / "mh.o")], check=True)
            subprocess.run([*cc, str(d / "t.c"), str(M / "psram_top_take.c"), str(M / "psram_top_logic.c"),
                            str(HEAP / "tlsf/tlsf.c"), str(d / "mh.o"), "-o", str(d / "t")], check=True)
            r = subprocess.run([str(d / "t")], capture_output=True, text=True, timeout=60)
            self.assertEqual(r.stdout.splitlines()[-1:], ["ok"], r.stdout + r.stderr)


if __name__ == "__main__":
    unittest.main()
