#pragma once
// Version 3 faces (27 Dec, tools/sprites_to_sd.py --pal8): 8-bit indexed frames, half the card bytes of version 2.
// The card is the face's bottleneck (1-bit SD bus at 40 MHz: Pip's 164 KB frames took 37-65 ms to read). After the
// 14-byte header (version 3, format 1): u16 band rows, u8 bands, then per band u16 n and n RGB565 colours, stored
// as version 2 frames hold their pixels. Frames are version 2's rows (u32 length, per row u16 x0, u16 count) with a
// u8 palette index per pixel; a row looks its pixels up in its band's palette (row / band rows).
// Shared by sprites.c (the home face, stills, measuring) and voicechat_pal.c. Host-tested (tests/host/test_face_pal8.py).
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#define P8_BANDS_MAX 8                                 // 466 rows in bands of 64: 8 tables, 4 KB
#define P8_TABLE_BYTES(bands) ((size_t)(bands) * 256 * 2)   // each band's table padded to 256: any index is in bounds

// The block's first 3 bytes, read from fd (at the header's end). False: not a block this keychain takes
// (bands must cover the frame's h rows exactly, at most P8_BANDS_MAX).
static inline bool p8_head(int fd, uint16_t h, uint16_t *band_rows, uint8_t *bands)
{
    uint8_t b[3];
    if (read(fd, b, 3) != 3) return false;
    *band_rows = (uint16_t)(b[0] | b[1] << 8);
    *bands = b[2];
    return *band_rows && *bands && *bands <= P8_BANDS_MAX && (h + *band_rows - 1) / *band_rows == *bands;
}

// The bands' colours into pal (P8_TABLE_BYTES(bands); the unused entries black). The block's bytes after its
// head, or 0 when it's short or a band has more than 256 colours. fd ends at frame 0.
static inline size_t p8_tables(int fd, uint8_t bands, uint16_t *pal)
{
    size_t got = 0;
    memset(pal, 0, P8_TABLE_BYTES(bands));
    for (int b = 0; b < bands; b++) {
        uint8_t nb[2];
        if (read(fd, nb, 2) != 2) return 0;
        unsigned n = nb[0] | nb[1] << 8;
        if (n == 0 || n > 256) return 0;
        size_t k = 0;
        ssize_t r;
        while (k < n * 2 && (r = read(fd, (uint8_t *)(pal + b * 256) + k, n * 2 - k)) > 0) k += (size_t)r;
        if (k != n * 2) return 0;
        got += 2 + n * 2;
    }
    return got;
}

typedef uint32_t __attribute__((may_alias)) p8_word_t;   // the index bytes read as words

// n indexes -> n RGB565 pixels through one band's table. The indexes come 4 at a time from aligned u32 reads (the
// row's bytes start anywhere: up to 3 first one by one); dst is written a pixel at a time (2-byte aligned).
static inline void p8_row(uint16_t *dst, const uint8_t *idx, unsigned n, const uint16_t *pal)
{
    while (n && ((uintptr_t)idx & 3)) { *dst++ = pal[*idx++]; n--; }
    const p8_word_t *w = (const p8_word_t *)idx;
    for (; n >= 4; n -= 4) {
        uint32_t v = *w++;   // little-endian: the first index in the low byte
        dst[0] = pal[v & 255];
        dst[1] = pal[(v >> 8) & 255];
        dst[2] = pal[(v >> 16) & 255];
        dst[3] = pal[v >> 24];
        dst += 4;
    }
    idx = (const uint8_t *)w;
    while (n--) *dst++ = pal[*idx++];
}

// A dozing face (sleep playing a one-loop face's idle): its colours at 45%, as dim_spans does to version 2 pixels.
static inline void p8_dim(uint16_t *pal, size_t entries)
{
    for (size_t i = 0; i < entries; i++) {
        uint16_t v = pal[i];
        pal[i] = (uint16_t)(((((v >> 11) & 31) * 115 >> 8) << 11) | ((((v >> 5) & 63) * 115 >> 8) << 5) | ((v & 31) * 115 >> 8));
    }
}

// A whole frame's rows (len bytes at p) into a w x h RGB565 picture, black outside the spans (stills, the voice
// chat's moving pal). False on a row that doesn't fit.
static inline bool p8_unpack_rows(const uint8_t *p, size_t len, uint16_t *px, uint16_t w, uint16_t h, const uint16_t *pal,
                                  uint16_t band_rows)
{
    const uint8_t *end = p + len;
    for (uint16_t y = 0; y < h; y++) {
        if (end - p < 4) return false;
        unsigned x0 = p[0] | p[1] << 8, n = p[2] | p[3] << 8;
        p += 4;
        if (x0 + n > w || (size_t)(end - p) < n) return false;
        uint16_t *row = px + (size_t)y * w;
        memset(row, 0, (size_t)w * 2);
        p8_row(row + x0, p, n, pal + (size_t)(y / band_rows) * 256);
        p += n;
    }
    return p == end;
}
