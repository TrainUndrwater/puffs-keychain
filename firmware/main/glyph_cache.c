// Letters stay unpacked (perf/30fps, 13 Dec). The fonts hold 4 bits a pixel; LVGL unpacks a
// letter to 8 bits, pixel by pixel, every time it draws it, and it draws the screen in 20
// strips a frame: 14-20% of a chat-scroll frame was this unpacking (profile). The linker
// wraps LVGL's lv_font_get_bitmap_fmt_txt (main/CMakeLists.txt), so every built-in-format
// font comes through here: the first time, LVGL unpacks as always and the result is copied
// to PSRAM; after that the kept copy is handed back as it is. Same pixels by construction.
// At most 256 KB + a 12 KB table, taken as letters are first drawn; when that is full or
// PSRAM is short, a letter is simply unpacked the old way.
#include <string.h>
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lvgl.h"
#include "src/draw/lv_draw_buf_private.h"
#include "src/font/lv_font_fmt_txt.h"
#include "glyph_cache_logic.h"

const void *__real_lv_font_get_bitmap_fmt_txt(lv_font_glyph_dsc_t *g_dsc, lv_draw_buf_t *draw_buf);

static void *gc_psram(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }
static gc_t s_gc = { .alloc = gc_psram };
static uint32_t s_hits, s_misses;
// two draw threads (one per core, 16 Dec) look letters up at once: the table is shared, so
// finding and adding go one at a time (a lookup is a few hundred ns; the unpacking isn't held)
static SemaphoreHandle_t s_gc_mux;
static void gc_lock(void)
{
    if (!s_gc_mux) {
        static portMUX_TYPE once = portMUX_INITIALIZER_UNLOCKED;
        SemaphoreHandle_t m = xSemaphoreCreateMutex();
        taskENTER_CRITICAL(&once);
        if (!s_gc_mux) { s_gc_mux = m; m = NULL; }
        taskEXIT_CRITICAL(&once);
        if (m) vSemaphoreDelete(m);
    }
    xSemaphoreTake(s_gc_mux, portMAX_DELAY);
}
static void gc_unlock(void) { xSemaphoreGive(s_gc_mux); }

const void *__wrap_lv_font_get_bitmap_fmt_txt(lv_font_glyph_dsc_t *g_dsc, lv_draw_buf_t *draw_buf)
{
    // only the drawing path (an A8 draw buffer to fill); anything else as before
    if (g_dsc->req_raw_bitmap || !draw_buf || !g_dsc->resolved_font || !g_dsc->gid.index) {
        return __real_lv_font_get_bitmap_fmt_txt(g_dsc, draw_buf);
    }
    const void *font = g_dsc->resolved_font->dsc;
    uint32_t gid = g_dsc->gid.index;
    gc_lock();
    lv_draw_buf_t *kept = gc_find(&s_gc, font, gid);
    if (kept) s_hits++; else s_misses++;
    gc_unlock();
    if (kept) return kept;
    const void *res = __real_lv_font_get_bitmap_fmt_txt(g_dsc, draw_buf);
    if (res != draw_buf) return res;   // nothing drawn into the buffer (an empty glyph): as before
    size_t bytes = (size_t)draw_buf->header.stride * draw_buf->header.h;
    if (bytes == 0 || bytes > draw_buf->data_size) return res;
    gc_lock();
    // the other thread may have kept it meanwhile; filled before unlocking, so a lookup
    // never hands out a half-copied letter
    lv_draw_buf_t *copy = gc_find(&s_gc, font, gid) ? NULL : gc_add(&s_gc, font, gid, sizeof(lv_draw_buf_t) + bytes);
    if (copy) {
        *copy = *draw_buf;
        copy->data = (uint8_t *)(copy + 1);
        copy->unaligned_data = copy->data;
        copy->data_size = bytes;
        copy->handlers = NULL;   // never freed or resized: LVGL only reads a glyph's pixels
        memcpy(copy->data, draw_buf->data, bytes);
    }
    gc_unlock();
    return res;
}

void glyph_cache_stats(uint32_t *letters, uint32_t *kb, uint32_t *hits, uint32_t *misses)
{
    *letters = (uint32_t)s_gc.count;
    *kb = (uint32_t)(s_gc.chunks * (GC_CHUNK / 1024));
    *hits = s_hits;
    *misses = s_misses;
}
