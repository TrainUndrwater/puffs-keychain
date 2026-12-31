// A PNG into RGB565 rows, one at a time, from memory (Mapbox's map: 366 x 150). Never the whole picture: 32 KB of what was unpacked
// last, two rows and the ROM's inflater (11 KB), all in PSRAM. 8 bits a channel or up to 256 colours, not interlaced; what is see-through lies on white.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef void (*png_row_cb)(void *ctx, int y, const uint16_t *row);
bool png_rows(const uint8_t *png, size_t n, int w, int h, png_row_cb row, void *ctx);   // false: not one of that size, or broken

// between the two halves (png_rows_logic.c is compiled on the Mac too): the packed bytes, a piece at a time, and where the unpacked ones go
typedef struct {
    const uint8_t *png;
    size_t n, at, left;            // left: of this IDAT
    int w, h, depth, type, y, k, bpp, stride;
    uint8_t pal[256][4], *cur, *prev;
    int npal;
    uint16_t *out;
    png_row_cb row;
    void *ctx;
    bool bad;
} png_t;
bool png_open(png_t *p, const uint8_t *png, size_t n, int w, int h);   // reads up to the first IDAT; sets stride (a row's bytes with its filter)
bool png_next(png_t *p, const uint8_t **in, size_t *len);              // the next piece of IDAT; false: no more
void png_take(png_t *p, const uint8_t *raw, size_t n);
static inline bool png_done(const png_t *p) { return !p->bad && p->y == p->h; }
