#pragma once
// Unpacked letters, kept: which font + glyph is where in a bump store (pure C, host-tested).
// Nothing is ever evicted; when the table or the store is full, new letters just aren't kept.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define GC_SLOTS 1024            // letters remembered (a power of two)
#define GC_CHUNK (32 * 1024)     // the store grows by this
#define GC_CHUNKS 4              // 128 KB at most (256 until 27 Dec, memory batch: glyph_cache_minute says if it misses)

typedef struct {
    const void *font;            // NULL: empty
    uint32_t gid;
    void *item;                  // what was stored (the caller's record + pixels)
} gc_slot_t;

typedef struct {
    gc_slot_t *slot;             // GC_SLOTS of them
    uint8_t *chunk[GC_CHUNKS];
    size_t used;                 // bytes used in the newest chunk
    int chunks, count;
    void *(*alloc)(size_t);      // PSRAM on the keychain
} gc_t;

void *gc_find(const gc_t *c, const void *font, uint32_t gid);
// room for n bytes under that key (8-byte aligned), or NULL when full / out of memory
void *gc_add(gc_t *c, const void *font, uint32_t gid, size_t n);
