#pragma once
// A PSRAM buffer taken when its work comes and let go after (27 Dec memory batch 2: the Sonos buffers, the Music
// worker's, Gallery's lists). Only asked for when PSRAM's largest piece holds it with spare left (a failed ask of
// 4 KB or more gives away mem_rescue's last-resort block); short: the frame pool's spares once (bigbuf_trim_all),
// then once more; still short: NULL, the caller's soft way (the Mac's way, the job skipped, an empty Gallery).
// Pure: tests/host/test_mem_batch2.py
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    size_t (*largest)(void *ctx);            // PSRAM's largest free piece now
    void *(*alloc)(void *ctx, size_t n);     // the buffer, or NULL
    void (*trim)(void *ctx);                 // bigbuf_trim_all (may be NULL)
    void *ctx;
} lazy_take_ops_t;

static inline void *lazy_take(const lazy_take_ops_t *o, size_t n, size_t spare)
{
    for (int k = 0; k < 2; k++) {
        if (o->largest(o->ctx) >= n + spare) {
            void *p = o->alloc(o->ctx, n);
            if (p) return p;
        }
        if (k || !o->trim) break;
        o->trim(o->ctx);
    }
    return NULL;
}

// held and unused this long: let go (unsigned ms: wraps safely)
static inline bool lazy_idle_due(bool held, uint32_t now_ms, uint32_t used_ms, uint32_t idle_ms)
{
    return held && (uint32_t)(now_ms - used_ms) >= idle_ms;
}
