#include "call_mem.h"
#include <string.h>
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "use_log.h"
#if CALL_MEM_REC
#include <stdio.h>
#include "esp_cpu_utils.h"
#include "esp_debug_helpers.h"
#include "heap_rec.h"
#include "mem_note.h"
#include "multi_heap.h"
#include "psram_top.h"
#endif

#if CALL_MEM_REC
#if !CONFIG_HEAP_POISONING_DISABLED || CONFIG_HEAP_TASK_TRACKING
#error "a block's size is read from the word before it: not so with the heap's own checks on (CALL_MEM_REC 0)"
#endif
_Static_assert(sizeof(hr_t) <= 32 * 1024, "the talk's recorder");
void *__real_multi_heap_malloc(multi_heap_handle_t h, size_t n);
void *__real_multi_heap_aligned_alloc_offs(multi_heap_handle_t h, size_t n, size_t a, size_t o);
void *__real_multi_heap_realloc(multi_heap_handle_t h, void *p, size_t n);
void __real_multi_heap_free(multi_heap_handle_t h, void *p);

typedef enum { REC_OFF, REC_TALK, REC_AFTER, REC_STOP, REC_WRITE } rec_state_t;
static portMUX_TYPE s_rmux = portMUX_INITIALIZER_UNLOCKED;
static volatile uintptr_t s_lo, s_span;                     // the addresses watched, from start-up on
static hr_t *s_rec;                                         // NULL while written: under s_rmux
static EXT_RAM_BSS_ATTR hr_t *s_out;                        // main loop's
static volatile rec_state_t s_state;
static EXT_RAM_BSS_ATTR uint32_t s_rt0, s_rend, s_rlast;    // ticks (ms)
static EXT_RAM_BSS_ATTR uintptr_t s_hlo, s_hhi;
static EXT_RAM_BSS_ATTR int s_line_i, s_line_n, s_near_n;
static EXT_RAM_BSS_ATTR char s_stand[2][168];
#define BOOT_N 4
#define BOOT_PC 9
static EXT_RAM_BSS_ATTR struct { void *p; unsigned size, ms, pc[BOOT_PC]; char who[12]; } s_boot[BOOT_N];
static volatile bool s_booting;

// a boot block: rare, so its callers can be had (the windows go to the stack: some us)
static __attribute__((noinline)) void boot_note(void *p, unsigned size, bool free)
{
    if (size < 96 * 1024 || size > 256 * 1024) return;
    unsigned pc[BOOT_PC] = { 0 };
    if (!free) {
        esp_backtrace_frame_t f = { 0 };
        esp_backtrace_get_start(&f.pc, &f.sp, &f.next_pc);
        for (int i = -3; i < BOOT_PC && f.next_pc && esp_backtrace_get_next_frame(&f); i++)   // (not this file's two and the heap's first)
            if (i >= 0) pc[i] = esp_cpu_process_stack_pc(f.pc);
    }
    const char *who = pcTaskGetName(NULL);
    portENTER_CRITICAL(&s_rmux);
    for (int i = 0; i < BOOT_N; i++) {
        if (s_boot[i].p != (free ? p : NULL)) continue;
        s_boot[i].p = free ? NULL : p;
        s_boot[i].size = size;
        s_boot[i].ms = xTaskGetTickCount();
        memcpy(s_boot[i].pc, pc, sizeof(pc));
        strlcpy(s_boot[i].who, who, sizeof(s_boot[i].who));
        break;
    }
    portEXIT_CRITICAL(&s_rmux);
}
// The HR_PC that asked, past the heap (IRAM, the C library with it) and LVGL's ways to it. Some us: only while a talk is noted
void *lv_malloc(size_t n);
void *lv_malloc_core(size_t n);
static __attribute__((noinline)) void who_asked(uint32_t *pc)
{
    esp_backtrace_frame_t f = { 0 };
    esp_backtrace_get_start(&f.pc, &f.sp, &f.next_pc);
    for (int i = -1, k = 0; i < 12 && k < HR_PC && f.next_pc && esp_backtrace_get_next_frame(&f); i++) {
        uint32_t c = esp_cpu_process_stack_pc(f.pc);
        if (i < 0 || c - HR_CODE >= 1u << 22 || c - (uintptr_t)lv_malloc < 0x90 || c - (uintptr_t)lv_malloc_core < 0x40) continue;   // (rec_note first)
        pc[k++] = c;
    }
}
// Who asked for what stands, from start-up on: a talk's list knows only the talk's own, and what splits PSRAM was mostly there before (31 Dec)
#define STOOD_N   512
#define STOOD_MIN 1024
static EXT_RAM_BSS_ATTR struct { void *p; uint32_t pc[HR_PC]; } s_stood[STOOD_N];   // by address: one that lands on another's place takes it
#define STOOD(p) (&s_stood[((uint32_t)(uintptr_t)(p) >> 2) * 2654435761u >> 23])
// In the program's own memory, not IRAM: a PSRAM block is only ever taken or freed with the cache on. No logging in here
static __attribute__((noinline)) void rec_note(void *p, bool free)
{
    if (xPortInIsrContext()) return;
    unsigned size = ((const unsigned *)p)[-1] & ~3u;        // the heap's own word (TLSF): what the block holds
    uint32_t pc[HR_PC] = { 0 };
    if (!free && (s_rec || size >= STOOD_MIN)) who_asked(pc);
    if (size >= STOOD_MIN) {
        portENTER_CRITICAL(&s_rmux);
        if (!free) { STOOD(p)->p = p; memcpy(STOOD(p)->pc, pc, sizeof(pc)); }
        else if (STOOD(p)->p == p) STOOD(p)->p = NULL;
        portEXIT_CRITICAL(&s_rmux);
    }
    if (s_booting) { boot_note(p, size, free); return; }
    if (!s_rec) return;
    uint32_t t = xTaskGetTickCount() - s_rt0;
    const void *me = xTaskGetCurrentTaskHandle();
    const char *who = pcTaskGetName(NULL);
    portENTER_CRITICAL(&s_rmux);
    hr_t *r = s_rec;
    if (r) {
        if (free) hr_free(r, t, (uintptr_t)p, size);
        else { hr_alloc(r, t, (uintptr_t)p, size, hr_task(r, me, who)); hr_from_code(r, (uintptr_t)p, pc); }
    }
    portEXIT_CRITICAL(&s_rmux);
}
#define SEEN(p) ((uintptr_t)(p) - s_lo < s_span && (s_rec || s_booting || ((const unsigned *)(p))[-1] >= STOOD_MIN))   // (no talk: the bigger only)
void *IRAM_ATTR __wrap_multi_heap_malloc(multi_heap_handle_t h, size_t n)
{
    void *p = __real_multi_heap_malloc(h, n);
    if (SEEN(p)) rec_note(p, false);
    return p;
}
void *IRAM_ATTR __wrap_multi_heap_aligned_alloc_offs(multi_heap_handle_t h, size_t n, size_t a, size_t o)
{
    void *p = __real_multi_heap_aligned_alloc_offs(h, n, a, o);
    if (SEEN(p)) rec_note(p, false);
    return p;
}
void *IRAM_ATTR __wrap_multi_heap_realloc(multi_heap_handle_t h, void *p, size_t n)
{
    if (SEEN(p)) rec_note(p, true);                         // before: its place can be another task's at once
    void *q = __real_multi_heap_realloc(h, p, n);
    void *is = q ? q : p;                                   // (no room: it stays where it was)
    if (SEEN(is)) rec_note(is, false);
    return q;
}
void IRAM_ATTR __wrap_multi_heap_free(multi_heap_handle_t h, void *p)
{
    if (SEEN(p)) rec_note(p, true);
    __real_multi_heap_free(h, p);
}

// the walks hold the heap's lock: nothing in them allocates or logs
typedef struct { hr_t *r; uint32_t ms; int n; bool first; } holes_t;
static bool holes_cb(walker_heap_into_t heap, walker_block_info_t b, void *user)
{
    holes_t *h = user;
    if (heap.end - heap.start < CALL_REC_HEAP) return true;   // PSRAM is two heaps: 53 KB left over by the program, and the one meant (31 Dec: the first talk's list was of the small one)
    if (h->first) {   // noting starts under the heap's lock: what comes after this is in the list, what came before in the walk
        h->first = false;
        hr_from(h->r, (uintptr_t)heap.start);
        s_hlo = heap.start;
        s_hhi = heap.end;
        portENTER_CRITICAL(&s_rmux);
        s_rec = h->r;
        portEXIT_CRITICAL(&s_rmux);
        s_lo = s_hlo;
        s_span = s_hhi - s_hlo;
    }
    if (b.used || b.size < HR_HOLE_MIN || h->n >= HR_HOLES || (uintptr_t)b.ptr < s_hlo || (uintptr_t)b.ptr >= s_hhi) return true;
    h->n++;
    portENTER_CRITICAL(&s_rmux);
    hr_hole(h->r, h->ms, (uintptr_t)b.ptr, b.size);
    portEXIT_CRITICAL(&s_rmux);
    return true;
}
static void rec_mark(int what)
{
    portENTER_CRITICAL(&s_rmux);
    if (s_rec) hr_mark(s_rec, xTaskGetTickCount() - s_rt0, what);
    portEXIT_CRITICAL(&s_rmux);
}
static void rec_begin(void)
{
    portENTER_CRITICAL(&s_rmux);
    rec_state_t was = s_state;
    if (was == REC_TALK || was == REC_AFTER) {               // a talk soon after the last: in its list
        hr_mark(s_rec, xTaskGetTickCount() - s_rt0, HR_START);
        s_state = REC_TALK;
    }
    portEXIT_CRITICAL(&s_rmux);
    if (was == REC_TALK || was == REC_AFTER) return;
    if (was != REC_OFF) { use_log("hr: this talk isn't noted, the last one is still being written"); return; }
    size_t f = heap_caps_get_free_size(MALLOC_CAP_SPIRAM), l = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    hr_t *r = f >= CALL_REC_FREE_KB * 1024 && l >= CALL_REC_BLOCK_KB * 1024 ? psram_top_alloc(sizeof(hr_t)) : NULL;
    if (!r) { use_log("hr: this talk isn't noted, PSRAM free %u largest %u KB", (unsigned)(f / 1024), (unsigned)(l / 1024)); return; }
    hr_init(r);
    s_rt0 = xTaskGetTickCount();
    holes_t h = { .r = r, .first = true };
    heap_caps_walk(MALLOC_CAP_SPIRAM, holes_cb, &h);
    rec_mark(HR_START);
    s_state = REC_TALK;
}
static void rec_end(void)
{
    if (s_state != REC_TALK) return;
    rec_mark(HR_END);
    s_rend = xTaskGetTickCount();
    s_state = REC_AFTER;
}

// Small blocks that stand between two big free pieces, by size, taker and kind (mem_note.c: a first word that points into the program)
#define RUN_FREE (32 * 1024)
#define RUN_USED (64 * 1024)
#define RUN_N 24
#define KIND_N 48
typedef struct { unsigned size, word, n; const char *who; } stand_t;
typedef struct { uintptr_t p; unsigned size, left, right; } near_t;   // left, right: the free ones it stands between
typedef struct { near_t near[HR_NEAR]; int nears; size_t left[RUN_N], right[RUN_N], last; const hr_t *r; uintptr_t from[RUN_N], to[RUN_N], at; size_t used; int runs, run, kinds; unsigned others; stand_t k[KIND_N]; } runs_t;
_Static_assert(sizeof(runs_t) <= sizeof(((hr_t *)0)->cur), "it borrows that room");
static bool runs_cb(walker_heap_into_t heap, walker_block_info_t b, void *user)
{
    (void)heap;
    runs_t *u = user;
    if (b.used) { u->used += b.size; return true; }
    if (b.size < RUN_FREE) return true;
    if (u->at && u->used && u->used < RUN_USED && u->runs < RUN_N) { u->left[u->runs] = u->last; u->right[u->runs] = b.size; u->from[u->runs] = u->at; u->to[u->runs++] = (uintptr_t)b.ptr; }
    u->at = (uintptr_t)b.ptr;
    u->last = b.size;
    u->used = 0;
    return true;
}
static bool stand_cb(walker_heap_into_t heap, walker_block_info_t b, void *user)
{
    (void)heap;
    runs_t *u = user;
    while (u->run < u->runs && (uintptr_t)b.ptr >= u->to[u->run]) u->run++;
    if (u->run == u->runs) return false;
    if (!b.used || b.size >= HR_BIG_MIN || (uintptr_t)b.ptr < u->from[u->run]) return true;
    unsigned w = *(const unsigned *)b.ptr;
    if (!mem_in_program(w)) w = 0;
    const char *who = hr_who(u->r, (uintptr_t)b.ptr);
    int i = 0;
    while (i < u->kinds && !(u->k[i].size == b.size && u->k[i].word == w && u->k[i].who == who)) i++;
    if (i == KIND_N) { u->others++; return true; }
    if (i == u->kinds) u->k[u->kinds++] = (stand_t){ .size = b.size, .word = w, .who = who };
    u->k[i].n++;
    return true;
}
// In the two places whose smaller neighbour is the biggest, piece by piece: without them the two would be one
static size_t worth(const runs_t *u, int i) { return u->left[i] < u->right[i] ? u->left[i] : u->right[i]; }
static bool near_cb(walker_heap_into_t heap, walker_block_info_t b, void *user)
{
    (void)heap;
    runs_t *u = user;
    if (!b.used || (uintptr_t)b.ptr < u->from[u->run]) return true;
    if ((uintptr_t)b.ptr >= u->to[u->run] || u->nears >= u->kinds) return false;
    u->near[u->nears++] = (near_t){ .p = (uintptr_t)b.ptr, .size = b.size, .left = u->left[u->run], .right = u->right[u->run] };
    return true;
}
static void near_find(runs_t *u)
{
    for (int k = 0; k < 2; k++) {
        int best = -1;
        for (int i = 0; i < u->runs; i++) if (u->left[i] && (best < 0 || worth(u, i) > worth(u, best))) best = i;
        if (best < 0) return;
        u->run = best;
        u->kinds = u->nears + HR_NEAR / 2;                  // (as many of it at most)
        heap_caps_walk(MALLOC_CAP_SPIRAM, near_cb, u);
        u->left[best] = 0;
    }
}
static void near_line(const hr_t *r, int i, char *out, size_t n)
{
    const near_t *a = &((const runs_t *)r->cur)->near[i];
    char pc[HR_PC * 9 + 1];
    const bool talks = hr_code(r, a->p, pc, sizeof(pc)) > 0;
    int k = 0;
    portENTER_CRITICAL(&s_rmux);
    const bool stood = !talks && STOOD(a->p)->p == (void *)a->p;
    uint32_t c[HR_PC];
    memcpy(c, STOOD(a->p)->pc, sizeof(c));
    portEXIT_CRITICAL(&s_rmux);
    if (!talks) pc[0] = 0;
    for (int i = 0; stood && i < HR_PC && c[i]; i++) k += snprintf(pc + k, sizeof(pc) - k, " %x", (unsigned)c[i]);
    const char *who = hr_who(r, a->p);
    snprintf(out, n, "hr n%d %u|%u KB apart: %u B at %x, %s:%s%s", i, a->left / 1024, a->right / 1024, a->size, (unsigned)a->p, who ? who : "-", talks ? "" : " from before", pc);
}
static void stand_lines(hr_t *r)
{
    runs_t *u = (runs_t *)r->cur;                           // (folded by now)
    memset(u, 0, sizeof(*u));
    u->r = r;
    heap_caps_walk(MALLOC_CAP_SPIRAM, runs_cb, u);
    if (u->runs) heap_caps_walk(MALLOC_CAP_SPIRAM, stand_cb, u);
    for (int l = 0, len; l < 2; l++) {
        len = snprintf(s_stand[l], sizeof(s_stand[l]), "hr o%d %d places, %u other kinds:", l, u->runs, u->others);
        for (int k = 0; k < 4; k++) {
            stand_t *top = NULL;
            for (int i = 0; i < u->kinds; i++) if (u->k[i].n && (!top || u->k[i].n > top->n)) top = &u->k[i];
            if (!top) break;
            len += snprintf(s_stand[l] + len, sizeof(s_stand[l]) - len, " %u*%u/%s/%x", top->size, top->n, top->who ? top->who : "-", top->word);   // -: from before
            top->n = 0;
        }
    }
    near_find(u);                                           // (its list stays in r->cur till it's written)
    s_near_n = u->nears;
}
static void rec_stop(void)
{
    portENTER_CRITICAL(&s_rmux);
    hr_t *r = s_rec;
    s_rec = NULL;                                           // (a task just past the compare finds none)
    portEXIT_CRITICAL(&s_rmux);
    s_rlast = xTaskGetTickCount() - s_rt0;
    int n, half = hr_swap(r, &n);
    hr_fold(r, half, n);
    hr_mark(r, s_rlast, HR_LAST);
    holes_t h = { .r = r, .ms = s_rlast };
    heap_caps_walk(MALLOC_CAP_SPIRAM, holes_cb, &h);
    stand_lines(r);
    s_out = r;
    s_line_n = hr_lines(r);
    s_line_i = -4;                                          // two that say what it is, two for who stands
    s_state = REC_WRITE;
}
void call_mem_poll(void (*say)(const char *))
{
    if (s_state == REC_OFF) return;
    if (s_state != REC_WRITE) {
        portENTER_CRITICAL(&s_rmux);
        bool over = s_state == REC_AFTER && xTaskGetTickCount() - s_rend >= CALL_REC_AFTER_MS;
        if (over) s_state = REC_STOP;                       // (a talk that begins from here on isn't noted)
        int n, half = hr_swap(s_rec, &n);
        portEXIT_CRITICAL(&s_rmux);
        hr_fold(s_rec, half, n);                            // (only this loop folds and stops)
        if (over) rec_stop();
        return;
    }
    const hr_t *r = s_out;
    char line[176];
    for (int k = 0; k < 3; k++, s_line_i++) {               // three each 2 s: the log goes out 15 KB at a time at most
        if (s_line_i == -4)
            snprintf(line, sizeof(line), "hr 1 heap %x to %x, base %x, own %x+%u, %u ms, talk over at %u, %d lines", (unsigned)s_hlo, (unsigned)s_hhi,
                     (unsigned)r->base, (unsigned)(uintptr_t)r, (unsigned)sizeof(hr_t), (unsigned)s_rlast, (unsigned)(s_rend - s_rt0), s_line_n);
        else if (s_line_i == -3)
            snprintf(line, sizeof(line), "hr 2 big %d, again %u, lost %u takes %u frees from %u ms; small %d of %d00 ms, lost %u", r->n, r->again,
                     r->lost_a, r->lost_f, (unsigned)r->lost_ms, r->sum_n, r->step, r->lost_sum);
        else if (s_line_i < 0) strlcpy(line, s_stand[s_line_i + 2], sizeof(line));
        else if (s_line_i < s_near_n) near_line(r, s_line_i, line, sizeof(line));
        else if (s_line_i < s_near_n + s_line_n) hr_line(r, s_line_i - s_near_n, line, sizeof(line));
        else {
            heap_caps_free(s_out);
            s_out = NULL;
            s_state = REC_OFF;
            return;
        }
        say(line);
    }
}
static bool span_cb(walker_heap_into_t heap, walker_block_info_t b, void *user)
{
    (void)b; (void)user;
    if (heap.end - heap.start < CALL_REC_HEAP) return false;
    s_lo = heap.start;
    s_span = heap.end - heap.start;
    return false;
}
void call_mem_boot(bool on)
{
    if (on) { s_booting = true; heap_caps_walk(MALLOC_CAP_SPIRAM, span_cb, NULL); return; }
    s_booting = false;
    for (int i = 0; i < BOOT_N; i++) {
        if (!s_boot[i].p) continue;
        char l[BOOT_PC * 9 + 1];
        int n = 0;
        for (int k = 0; k < BOOT_PC && s_boot[i].pc[k]; k++) n += snprintf(l + n, sizeof(l) - n, " %x", s_boot[i].pc[k]);
        l[n] = 0;
        use_log("boot block %u B at %x, %u ms, %s:%s", s_boot[i].size, (unsigned)(uintptr_t)s_boot[i].p, s_boot[i].ms, s_boot[i].who, l);
    }
}
#else
static void rec_begin(void) {}
static void rec_end(void) {}
void call_mem_poll(void (*say)(const char *)) { (void)say; }
void call_mem_boot(bool on) { (void)on; }
#endif

#if CONFIG_HEAP_USE_HOOKS
#include "esp_cpu_utils.h"
#include "esp_debug_helpers.h"
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool s_on;                                  // off, a hook is one compare
static bool s_call;                                         // who wants it on
static int s_want, s_by;                                    // CALL_MEM_DRAW...: now; since it was last said
static size_t s_sum_low, s_sum0;                            // the heaps' own lowest, summed: since it began, and as it began
static EXT_RAM_BSS_ATTR call_mem_t s_now[CALL_MEM_N], s_top[CALL_MEM_N], s_low[CALL_MEM_N];   // now, as they were the most, and at the lowest free
static EXT_RAM_BSS_ATTR unsigned s_now_pc[CALL_MEM_N][CALL_MEM_PC], s_low_pc[CALL_MEM_N][CALL_MEM_PC];
static unsigned s_sum, s_most;
static int s_missed;                                        // no place left for one
static int64_t s_t0, s_most_at, s_low_at;
static size_t s_free0, s_low_free;                          // free internal RAM as it began; the lowest since, under CALL_MEM_LOW (0: not that low)

// its callers: only of the few big ones, the windows go to the stack (some us). Not in IRAM: the lists are in PSRAM, so the cache is on
static __attribute__((noinline)) void callers(unsigned *pc)
{
    esp_backtrace_frame_t f = { 0 };
    esp_backtrace_get_start(&f.pc, &f.sp, &f.next_pc);
    for (int i = -2; i < CALL_MEM_PC && f.next_pc && esp_backtrace_get_next_frame(&f); i++)   // (not the hook and the heap's first)
        if (i >= 0) pc[i] = esp_cpu_process_stack_pc(f.pc);
}
void IRAM_ATTR esp_heap_trace_alloc_hook(void *ptr, size_t size, uint32_t caps)
{
    (void)caps;
    if (!s_on || size < CALL_MEM_MIN || !ptr || !esp_ptr_internal(ptr) || xPortInIsrContext()) return;
    const char *who = xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED ? "?" : pcTaskGetName(NULL);
    unsigned pc[CALL_MEM_PC] = { 0 };
    if (size >= CALL_MEM_PC_MIN) callers(pc);
    size_t left = heap_caps_get_free_size(MALLOC_CAP_INTERNAL), sum = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);   // (this one out of it already)
    portENTER_CRITICAL(&s_mux);
    int at = -1;
    for (int i = 0; i < CALL_MEM_N; i++) {
        if (s_now[i].p == ptr) { s_sum -= s_now[i].size; at = i; break; }   // (grown where it was)
        if (at < 0 && !s_now[i].p) at = i;
    }
    if (at < 0) s_missed++;
    else {
        s_now[at].p = ptr;
        s_now[at].size = size;
        strlcpy(s_now[at].who, who, sizeof(s_now[at].who));
        memcpy(s_now_pc[at], pc, sizeof(pc));
        s_sum += size;
        if (s_sum > s_most) { s_most = s_sum; s_most_at = esp_timer_get_time(); memcpy(s_top, s_now, sizeof(s_top)); }
    }
    if (sum < s_sum_low) s_sum_low = sum;
    if (call_mem_low(left, s_low_free)) {
        s_low_free = left;
        s_low_at = esp_timer_get_time();
        memcpy(s_low, s_now, sizeof(s_low));
        memcpy(s_low_pc, s_now_pc, sizeof(s_low_pc));
    }
    portEXIT_CRITICAL(&s_mux);
}
void IRAM_ATTR esp_heap_trace_free_hook(void *ptr)
{
    if (!s_on || !ptr || !esp_ptr_internal(ptr) || xPortInIsrContext()) return;
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < CALL_MEM_N; i++) if (s_now[i].p == ptr) { s_sum -= s_now[i].size; s_now[i].p = NULL; break; }
    portEXIT_CRITICAL(&s_mux);
}
static void hooks_begin(bool keep)       // keep: a drawing is being made, what it holds stays in the list
{
    s_on = false;
    size_t f = heap_caps_get_free_size(MALLOC_CAP_INTERNAL), sum = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    portENTER_CRITICAL(&s_mux);
    s_sum_low = s_sum0 = sum;
    s_by = s_want;
    if (!keep) { memset(s_now, 0, sizeof(s_now)); s_sum = 0; }
    memset(s_top, 0, sizeof(s_top));
    s_most = 0;
    s_missed = 0;
    s_free0 = f;
    s_low_free = 0;
    s_t0 = s_most_at = esp_timer_get_time();
    portEXIT_CRITICAL(&s_mux);
    s_on = true;
}
static void low_say(const char *what)    // once a talk, drawing or visit, only if it went that low (a practice: always)
{
    const bool always = s_by & CALL_MEM_PRACTICE;
    if (!what) what = always ? "practice" : s_by & CALL_MEM_DRAW ? "drawing" : "gallery";
    if (always && !s_low_free) use_log_keep("%s: internal RAM never under %u KB at a take", what, CALL_MEM_NOTE / 1024);
    if (!call_mem_say(s_low_free, s_sum_low, s_sum0, always)) return;
    char line[CALL_MEM_LINE];
    use_log_keep("%s: internal RAM down to %u KB at %d ms, heaps' own lows %u together, %u as it began", what, (unsigned)(s_low_free / 1024),
                 (int)((s_low_at - s_t0) / 1000), (unsigned)(s_sum_low / 1024), (unsigned)(s_free0 / 1024));
    call_mem_line(s_low, CALL_MEM_N, line, sizeof(line));
    use_log_keep("%s: held then: %s", what, line);
    for (int k = 0; k < CALL_MEM_BIG && call_mem_big(s_low, s_low_pc, CALL_MEM_N, k, line, sizeof(line)); k++) use_log("%s: low: %s", what, line);
    s_low_free = 0;
}
void call_mem_begin(void)
{
    rec_begin();                         // (its own block first: not among the talk's)
    if (s_want) { s_on = false; low_say(NULL); }   // what came before the talk, on its own
    s_call = true;
    hooks_begin(s_want);
}
void call_mem_end(const char *what)
{
    rec_end();
    if (!s_call) return;
    s_call = false;
    s_on = false;
    char line[CALL_MEM_LINE];
    call_mem_line(s_top, CALL_MEM_N, line, sizeof(line));
    use_log_keep("%s: internal RAM taken since it began, most %u KB at %d ms, %d not noted", what, s_most / 1024, (int)((s_most_at - s_t0) / 1000), s_missed);
    use_log_keep("%s: held at the most: %s", what, line);
    low_say(what);
    if (s_want) hooks_begin(true);       // (still at work)
}
void call_mem_watch(int who, bool on)
{
    portENTER_CRITICAL(&s_mux);
    const int was = s_want;
    s_want = on ? was | who : was & ~who;
    s_by |= s_want;
    const bool first = !was && s_want, last = was && !s_want;
    portEXIT_CRITICAL(&s_mux);
    if (s_call) return;                  // in a talk: in the talk's list, said at its end
    if (first) hooks_begin(false);
    if (!last) return;
    s_on = false;
    low_say(NULL);
}
#else
void call_mem_begin(void) { rec_begin(); }
void call_mem_end(const char *what) { (void)what; rec_end(); }
void call_mem_watch(int who, bool on) { (void)who; (void)on; }
#endif
