#include "mem_note.h"
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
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
// What keeps two big free pieces apart (28 Dec: 1.4 MB free as 565 + 232 + 578 + 102, the largest 576): the used bytes
// between two free ones of SPLIT_FREE or more, when they're few. The first block's size, and its first word when that
// points into the program (a class, a callback: the ELF names it), never its contents otherwise
// (The heap follows the program in the same range: 3c690fe0 and 3c665938 in a log were blocks, not code: 31 Dec)
extern char _ext_ram_bss_end;
bool mem_in_program(unsigned w) { return (w >= 0x3C000000u && w < (unsigned)(uintptr_t)&_ext_ram_bss_end) || (w >= 0x42000000u && w < 0x44000000u); }
#define SPLIT_FREE (64 * 1024)
#define SPLIT_USED (16 * 1024)
typedef struct { char *s; size_t cap, len; size_t free0, used, first; unsigned n, word, said; } split_t;
static bool split_cb(walker_heap_into_t heap, walker_block_info_t b, void *user)
{
    (void)heap;
    split_t *m = user;
    if (b.used) {
        if (!m->n++) {
            m->first = b.size;
            m->word = b.size >= 4 ? *(const unsigned *)b.ptr : 0;
            if (!mem_in_program(m->word)) m->word = 0;
        }
        m->used += b.size;
        return true;
    }
    if (b.size < SPLIT_FREE) return true;
    if (m->free0 && m->n && m->used < SPLIT_USED && m->said < 4 && m->len + 48 < m->cap) {
        m->said++;
        m->len += (size_t)snprintf(m->s + m->len, m->cap - m->len, " %u|%u: %u in %u B (%u, %x)", (unsigned)(m->free0 / 1024),
                                   (unsigned)(b.size / 1024), m->n, (unsigned)m->used, (unsigned)m->first, m->word);
    }
    m->free0 = b.size;
    m->used = m->n = 0;
    return true;
}
static void mem_splits(const char *where)
{
    char line[128] = "";
    split_t m = { .s = line, .cap = sizeof(line) };
    heap_caps_walk(MALLOC_CAP_SPIRAM, split_cb, &m);
    if (line[0]) use_log("psram split %s:%s", where ? where : "?", line);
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
    mem_splits(where);
}

// Who holds PSRAM: its used blocks added up by kind, the biggest first (31 Dec: what an app keeps once it's closed). A kind is
// the block's first word when that points into the program (an LVGL class: the ELF names it), else its size. Asked for by
// the device's memory tour ("mem" over /api/show, tools/app_memory.py), never on its own.
#define CENSUS_KINDS 160
#define CENSUS_SAID 24
typedef struct { unsigned key, n, bytes; } kind_t;
typedef struct { kind_t *k; int n; unsigned other; bool big; } census_t;   // big: this pass counts those of 4 KB and up, so the small ones can't fill the table first
static bool census_cb(walker_heap_into_t heap, walker_block_info_t b, void *user)
{
    (void)heap;
    census_t *c = user;
    if (!b.used || (b.size >= 4096) != c->big) return true;
    unsigned key = b.size >= 4 ? *(const unsigned *)b.ptr : 0;
    if (!mem_in_program(key) || b.size >= 4096) key = (unsigned)b.size;
    int i = 0;
    while (i < c->n && c->k[i].key != key) i++;
    if (i == CENSUS_KINDS) { c->other += b.size; return true; }
    if (i == c->n) c->k[c->n++] = (kind_t){ .key = key };
    c->k[i].n++;
    c->k[i].bytes += b.size;
    return true;
}
void mem_census(const char *where)
{
    census_t c = { .k = heap_caps_calloc(CENSUS_KINDS, sizeof(kind_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) };
    if (!c.k) return;
    for (int pass = 0; pass < 2; pass++) { c.big = !pass; heap_caps_walk(MALLOC_CAP_SPIRAM, census_cb, &c); }
    char line[128];
    size_t len = 0;
    for (int said = 0, part = 1; said < CENSUS_SAID; said++) {
        kind_t *top = NULL;
        for (int i = 0; i < c.n; i++) if (c.k[i].bytes && (!top || c.k[i].bytes > top->bytes)) top = &c.k[i];
        if (top) {
            len += (size_t)snprintf(line + len, sizeof(line) - len, top->key >= 0x3C000000u ? " %x*%u=%uK" : " %u*%u=%uK", top->key, top->n, top->bytes / 1024);
            top->bytes = 0;
        }
        if (len && (!top || len > 70 || said == CENSUS_SAID - 1)) { use_log("psram who %s %d:%s", where ? where : "?", part++, line); len = 0; }
        if (!top) break;
    }
    if (c.other) use_log("psram who %s: %u KB of other kinds", where ? where : "?", c.other / 1024);
    heap_caps_free(c.k);
}
