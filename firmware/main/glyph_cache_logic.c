#include "glyph_cache_logic.h"
#include <string.h>

static uint32_t gc_hash(const void *font, uint32_t gid)
{
    return (((uint32_t)(uintptr_t)font >> 2) * 2654435761u + gid * 40503u) & (GC_SLOTS - 1);
}

void *gc_find(const gc_t *c, const void *font, uint32_t gid)
{
    if (!c->slot) return NULL;
    for (uint32_t i = gc_hash(font, gid), k = 0; k < 16; k++, i = (i + 1) & (GC_SLOTS - 1)) {
        const gc_slot_t *s = &c->slot[i];
        if (!s->font) return NULL;
        if (s->font == font && s->gid == gid) return s->item;
    }
    return NULL;
}

void *gc_add(gc_t *c, const void *font, uint32_t gid, size_t n)
{
    n = (n + 7) & ~(size_t)7;
    if (!font || n == 0 || n > GC_CHUNK) return NULL;
    if (!c->slot) {
        c->slot = c->alloc(GC_SLOTS * sizeof(gc_slot_t));
        if (!c->slot) return NULL;
        memset(c->slot, 0, GC_SLOTS * sizeof(gc_slot_t));
    }
    if (c->count >= GC_SLOTS * 3 / 4) return NULL;   // stays sparse: lookups stay short
    gc_slot_t *s = NULL;
    for (uint32_t i = gc_hash(font, gid), k = 0; k < 16; k++, i = (i + 1) & (GC_SLOTS - 1)) {
        if (!c->slot[i].font) { s = &c->slot[i]; break; }
        if (c->slot[i].font == font && c->slot[i].gid == gid) return NULL;   // already kept
    }
    if (!s) return NULL;
    if (!c->chunks || c->used + n > GC_CHUNK) {
        if (c->chunks >= GC_CHUNKS) return NULL;
        uint8_t *m = c->alloc(GC_CHUNK);
        if (!m) return NULL;
        c->chunk[c->chunks++] = m;
        c->used = 0;
    }
    void *item = c->chunk[c->chunks - 1] + c->used;
    c->used += n;
    s->font = font;
    s->gid = gid;
    s->item = item;
    c->count++;
    return item;
}
