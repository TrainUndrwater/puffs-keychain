#pragma once
// The shared purple gradient's bands (ui_backdrop, ~141 KB of PSRAM in 37 small tiles: nav_chat_bands) are held only
// while one of their views shows: Messages, Alerts, the drawer (dark mode) or Voice notes (27 Dec: free them
// when Messages and Alerts are closed; until then made at boot and kept all day). The gradient is a design choice,
// so at an open it gets memory first, before the rows: tried with a small floor; short -> PSRAM's rescue
// (mem_rescue_give + bigbuf_trim_all, not in a call: the call's room is its own) and once more with the least floor;
// still short -> the flat-colour look, logged. Let go once no view of them has shown for CHAT_BANDS_GRACE_MS (a tick
// checks; a quick drawer -> app -> drawer keeps them). Pure: tests/host/test_mem_batch2.py
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CHAT_BANDS_FLOOR_KB   64   // PSRAM left free after the bands, first try
#define CHAT_BANDS_RESCUE_KB  16   // after the rescue (PSRAM_ROOM_SPARE)
#define CHAT_BANDS_GRACE_MS   3000 // no view shows this long (and none was taken for this long): freed
#define CHAT_BANDS_TICK_MS    1000

enum { CB_FLAT = 0, CB_HELD = 1, CB_TAKEN = 2, CB_TAKEN_RESCUED = 3 };

typedef struct {
    bool (*ready)(void *ctx);
    bool (*set)(void *ctx, size_t floor);      // ui_backdrop_set with that floor: true = made
    void (*rescue)(void *ctx);                 // mem_rescue_give + bigbuf_trim_all
    bool in_call;                              // no rescue: the call keeps its room
    void *ctx;
} chat_bands_ops_t;

// CB_HELD: already made (nothing done); CB_TAKEN(_RESCUED): made now; CB_FLAT: no room, the caller's flat colour
static inline int chat_bands_take(const chat_bands_ops_t *o)
{
    if (o->ready(o->ctx)) return CB_HELD;
    if (o->set(o->ctx, (size_t)CHAT_BANDS_FLOOR_KB * 1024)) return CB_TAKEN;
    if (o->in_call || !o->rescue) return CB_FLAT;
    o->rescue(o->ctx);
    return o->set(o->ctx, (size_t)CHAT_BANDS_RESCUE_KB * 1024) ? CB_TAKEN_RESCUED : CB_FLAT;
}

// The tick's question: free them now? (unsigned ms: wraps safely)
static inline bool chat_bands_should_free(bool ready, bool a_view_shows, uint32_t now_ms, uint32_t last_wanted_ms)
{
    return ready && !a_view_shows && (uint32_t)(now_ms - last_wanted_ms) >= CHAT_BANDS_GRACE_MS;
}
