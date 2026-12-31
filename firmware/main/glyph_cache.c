// Letters stay unpacked (perf/30fps, 13 Dec). The fonts hold 4 bits a pixel; LVGL unpacks a
// letter to 8 bits, pixel by pixel, every time it draws it, and it draws the screen in 20
// strips a frame: 14-20% of a chat-scroll frame was this unpacking (profile). The linker
// wraps LVGL's lv_font_get_bitmap_fmt_txt (main/CMakeLists.txt), so every built-in-format
// font comes through here: the first time, LVGL unpacks as always and the result is copied
// to PSRAM; after that the kept copy is handed back as it is. Same pixels by construction.
// At most 128 KB (GC_CHUNKS) + a 12 KB table, taken as letters are first drawn; when that is full or
// PSRAM is short, a letter is simply unpacked the old way.
#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "lvgl.h"
#include "src/draw/lv_draw_buf_private.h"
#include "src/font/lv_font_fmt_txt.h"
#include "glyph_cache_logic.h"
#include "psram_top.h"

const void *__real_lv_font_get_bitmap_fmt_txt(lv_font_glyph_dsc_t *g_dsc, lv_draw_buf_t *draw_buf);

// its 32 KB pieces are kept for good and taken as letters are first drawn (28 Dec: two of three by 8:34, mid-memory):
// at PSRAM's top, so none of them cuts the big free piece in two
static void *gc_psram(size_t n) { return psram_top_alloc(n); }
static gc_t s_gc = { .alloc = gc_psram };
static uint32_t s_hits, s_misses, s_unkept;   // unkept: a miss the store had no room for (full, or PSRAM short)

const void *__wrap_lv_font_get_bitmap_fmt_txt(lv_font_glyph_dsc_t *g_dsc, lv_draw_buf_t *draw_buf)
{
    // only the drawing path (an A8 draw buffer to fill); anything else as before
    if (g_dsc->req_raw_bitmap || !draw_buf || !g_dsc->resolved_font || !g_dsc->gid.index) {
        return __real_lv_font_get_bitmap_fmt_txt(g_dsc, draw_buf);
    }
    const void *font = g_dsc->resolved_font->dsc;
    uint32_t gid = g_dsc->gid.index;
    lv_draw_buf_t *kept = gc_find(&s_gc, font, gid);
    if (kept) { s_hits++; return kept; }
    s_misses++;
    const void *res = __real_lv_font_get_bitmap_fmt_txt(g_dsc, draw_buf);
    if (res != draw_buf) return res;   // nothing drawn into the buffer (an empty glyph): as before
    size_t bytes = (size_t)draw_buf->header.stride * draw_buf->header.h;
    if (bytes == 0 || bytes > draw_buf->data_size) return res;
    lv_draw_buf_t *copy = gc_add(&s_gc, font, gid, sizeof(lv_draw_buf_t) + bytes);
    if (!copy) { s_unkept++; return res; }
    *copy = *draw_buf;
    copy->data = (uint8_t *)(copy + 1);
    copy->unaligned_data = copy->data;
    copy->data_size = bytes;
    copy->handlers = NULL;   // never freed or resized: LVGL only reads a glyph's pixels
    memcpy(copy->data, draw_buf->data, bytes);
    return res;
}

void glyph_cache_stats(uint32_t *letters, uint32_t *kb, uint32_t *hits, uint32_t *misses)
{
    *letters = (uint32_t)s_gc.count;
    *kb = (uint32_t)(s_gc.chunks * (GC_CHUNK / 1024));
    *hits = s_hits;
    *misses = s_misses;
}

// battery.log, a line a minute while letters are drawn (27 Dec memory batch: the store's cap went 256 -> 128 KB; this
// is what tells whether Messages and Alerts now miss): the minute's hits, misses and misses not kept, and the store
bool glyph_cache_minute(char *out, size_t n)
{
    static uint32_t h0, m0, u0;
    uint32_t h = s_hits, m = s_misses, u = s_unkept;   // (the LVGL task's counters, read as they are)
    if (h == h0 && m == m0) return false;
    snprintf(out, n, "glyphs: %u hits %u misses %u not kept this minute, %d kept in %d of %d KB", (unsigned)(h - h0),
             (unsigned)(m - m0), (unsigned)(u - u0), s_gc.count, s_gc.chunks * (GC_CHUNK / 1024), GC_CHUNKS * (GC_CHUNK / 1024));
    h0 = h; m0 = m; u0 = u;
    return true;
}
