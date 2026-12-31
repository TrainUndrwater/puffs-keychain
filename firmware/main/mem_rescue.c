#include "mem_rescue.h"
#include "mem_rescue_logic.h"
#include <stdatomic.h>
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "bigbuf.h"
#include "live.h"
#include "psram_top.h"   // the block from PSRAM's top, the same end each time (27 Dec)
#include "ota.h"    // ota_pulling: not taken again while an install comes in (27 Dec)
#include "use_log.h"

static _Atomic(void *) s_res;
static atomic_uint s_fails;
static atomic_size_t s_fail_size;
static atomic_uint s_kind_n[MEM_FAIL_KINDS];   // failures per kind since the last line (28 Dec)
static atomic_int s_kind_last = -1;
static atomic_bool s_given;          // the block went for a failure (not for a call)
static TaskHandle_t s_task;
static size_t s_internal_all;        // internal memory, used and free

// Any task, just after an allocation failed (outside the heap's lock): no logging here, only the free and the wake
static void failed_cb(size_t size, uint32_t caps, const char *fn)
{
    (void)fn;
    // light sleep's own buffer (8800 B at every dot, retention memory only): it sleeps without it, and PSRAM can't
    // stand in, yet each miss gave the block away for 30 s (28 Dec)
    if (size < MEM_RESCUE_MIN_B || (caps & MALLOC_CAP_RETENTION)) return;
    int k = mem_fail_kind(caps & MALLOC_CAP_DMA, caps & MALLOC_CAP_SPIRAM, caps & MALLOC_CAP_INTERNAL);
    if (mem_fail_hopeless(k, size, s_internal_all)) return;
    atomic_fetch_add(&s_kind_n[k], 1);
    atomic_store(&s_kind_last, k);
    atomic_fetch_add(&s_fails, 1);
    atomic_store(&s_fail_size, size);
    void *p = atomic_exchange(&s_res, NULL);
    if (p) { heap_caps_free(p); atomic_store(&s_given, true); }
    if (s_task) xTaskNotifyGive(s_task);
}

static void take_block(void)
{
    if (atomic_load(&s_res)) return;
    void *p = psram_top_alloc(MEM_RESCUE_KB * 1024);   // at the top: given and taken again, never mid-heap
    void *was = NULL;
    if (p && !atomic_compare_exchange_strong(&s_res, &was, p)) heap_caps_free(p);
}

static void rescue_task(void *arg)
{
    (void)arg;
    unsigned seen = 0;
    int64_t said = 0;
    mem_retake_t calm = { .calm_since = -1 };
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(2000));
        unsigned n = atomic_load(&s_fails);
        bool failed = n != seen;
        if (failed) {
            seen = n;
            // the pool's spare frame blocks (its own lock, never the display's), only when it holds some (27 Dec 14:42:
            // "pool trimmed" on every wake with nothing pooled)
            size_t pooled = bigbuf_pooled();
            if (pooled) bigbuf_trim_all();
            int64_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;
            if (!said || now - said > 10000) {
                said = now;
                use_log("psram rescue: %u failed allocs (last %u B), reserve %s, pool %s; free %u largest %u KB", n,
                        (unsigned)atomic_load(&s_fail_size), atomic_exchange(&s_given, false) ? "given" : "already out",
                        pooled ? "trimmed" : "empty",
                        (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                        (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
                unsigned kn[MEM_FAIL_KINDS];
                for (int i = 0; i < MEM_FAIL_KINDS; i++) kn[i] = atomic_exchange(&s_kind_n[i], 0);
                use_log("psram rescue: last failed ask %s; since last line internal %u psram %u dma %u any %u; internal free %u largest %u",
                        mem_fail_name(atomic_load(&s_kind_last)), kn[MEM_FAIL_INTERNAL], kn[MEM_FAIL_PSRAM], kn[MEM_FAIL_DMA],
                        kn[MEM_FAIL_ANY], (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
            }
        }
        live_keep_tick();   // a call's kept buffers, back after their grace (before the look below)
        // taken again once PSRAM's largest piece has been MEM_RESCUE_RETAKE_KB for MEM_RESCUE_HOLD_MS straight (27 Dec:
        // out for a whole run, every failure restarting the hold): not in a call or an install
        int64_t t = xTaskGetTickCount() * portTICK_PERIOD_MS;
        size_t lg = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
        if (mem_retake_due(&calm, t, atomic_load(&s_res) != NULL, failed || live_busy() || ota_pulling(), lg)) {
            take_block();
            if (atomic_load(&s_res))
                use_log("psram reserve: back (%u KB); PSRAM free %u largest %u KB", MEM_RESCUE_KB,
                        (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                        (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        }
    }
}

void mem_rescue_init(void)
{
    take_block();
    s_internal_all = heap_caps_get_total_size(MALLOC_CAP_INTERNAL);
    heap_caps_register_failed_alloc_callback(failed_cb);
    if (xTaskCreateWithCaps(rescue_task, "memrescue", 3072, NULL, 2, &s_task, MALLOC_CAP_SPIRAM) != pdPASS) s_task = NULL;
}

void mem_rescue_give(void)
{
    void *p = atomic_exchange(&s_res, NULL);
    if (p) heap_caps_free(p);
}

bool mem_rescue_held(void) { return atomic_load(&s_res) != NULL; }
