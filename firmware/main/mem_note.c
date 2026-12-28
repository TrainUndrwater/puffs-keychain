#include "mem_note.h"
#include <stddef.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "use_log.h"

// the pool's own (bigbuf.c) when the build has it; without the pool nothing is held
__attribute__((weak)) size_t bigbuf_pooled(void) { return 0; }
__attribute__((weak)) int bigbuf_fixed_free(void) { return -1; }

void mem_note(const char *where)
{
    size_t pooled = bigbuf_pooled();
    int fixed = bigbuf_fixed_free();
    use_log("mem %s: internal free %u low %u largest %u KB; PSRAM free %u largest %u KB, pooled %u KB, frame blocks free %d", where ? where : "?",
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
            (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024), (unsigned)(pooled / 1024), fixed);
}

// PSRAM's big blocks in address order, sizes only: U used, F free (26 Dec: what sits in the 280 KB hole after a clip).
// Neighbouring small ones are summed into "+n" so the line stays short. The walk holds the heap's lock: nothing in the
// callback allocates or logs.
typedef struct { char *s; size_t cap, len; size_t small_used, small_free; } map_t;
static void flush_small(map_t *m)
{
    if (m->small_used + m->small_free >= 16 * 1024 && m->len < m->cap)
        m->len += (size_t)snprintf(m->s + m->len, m->cap - m->len, " +%u/%u", (unsigned)(m->small_used / 1024), (unsigned)(m->small_free / 1024));
    m->small_used = m->small_free = 0;
}
static bool walk_cb(walker_heap_into_t heap, walker_block_info_t b, void *user)
{
    (void)heap;
    map_t *m = user;
    if (m->len + 16 >= m->cap) return false;
    if (b.size < MEM_MAP_MIN) { if (b.used) m->small_used += b.size; else m->small_free += b.size; return true; }
    flush_small(m);
    m->len += (size_t)snprintf(m->s + m->len, m->cap - m->len, " %c%u", b.used ? 'U' : 'F', (unsigned)(b.size / 1024));
    return true;
}
void mem_map(const char *where)
{
    static char line[600];
    map_t m = { .s = line, .cap = sizeof(line) };
    line[0] = 0;
    heap_caps_walk(MALLOC_CAP_SPIRAM, walk_cb, &m);
    flush_small(&m);
    // use_log cuts a line at ~137 characters (26 Dec): in pieces of up to 90, each numbered, cut between blocks
    const char *p = line;
    int part = 1;
    while (*p) {
        const char *end = p;
        for (const char *q = p; *q && q - p <= MEM_MAP_PIECE; q++) if (q[0] == ' ' && q > p) end = q;
        if (strlen(p) <= MEM_MAP_PIECE) end = p + strlen(p);
        if (end == p) end = p + strlen(p);
        use_log("psram map %s %d:%.*s", where ? where : "?", part++, (int)(end - p), p);
        p = end;
    }
}
