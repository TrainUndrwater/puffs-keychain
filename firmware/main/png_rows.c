#include "png_rows.h"
#include <string.h>
#include "esp_heap_caps.h"
#include "miniz.h"   // the ROM's tinfl

bool png_rows(const uint8_t *png, size_t n, int w, int h, png_row_cb row, void *ctx)
{
    enum { DICT = TINFL_LZ_DICT_SIZE };
    png_t *p = heap_caps_malloc(sizeof(*p), MALLOC_CAP_SPIRAM);
    if (!p || !png_open(p, png, n, w, h)) { heap_caps_free(p); return false; }
    const size_t s = (size_t)p->stride;
    tinfl_decompressor *r = heap_caps_malloc(sizeof(*r), MALLOC_CAP_SPIRAM);
    uint8_t *mem = heap_caps_calloc(1, DICT + 2 * s + (size_t)w * 2, MALLOC_CAP_SPIRAM);   // the pixels first: even
    bool ok = false;
    if (r && mem) {
        uint8_t *dict = mem + (size_t)w * 2;
        p->out = (uint16_t *)mem;
        p->cur = dict + DICT;
        p->prev = p->cur + s;
        p->row = row;
        p->ctx = ctx;
        tinfl_init(r);
        const uint8_t *in = NULL;
        size_t left = 0, at = 0;
        bool more = true;
        tinfl_status st = TINFL_STATUS_NEEDS_MORE_INPUT;
        while (st > TINFL_STATUS_DONE && !p->bad) {
            if (!left && st == TINFL_STATUS_NEEDS_MORE_INPUT && !(more = png_next(p, &in, &left))) break;   // cut short
            size_t got = left, room = DICT - at;
            st = tinfl_decompress(r, in, &got, dict, dict + at, &room, TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_HAS_MORE_INPUT);
            in += got;
            left -= got;
            png_take(p, dict + at, room);
            at = (at + room) & (DICT - 1);
        }
        ok = png_done(p);
    }
    heap_caps_free(mem);
    heap_caps_free(r);
    heap_caps_free(p);
    return ok;
}
