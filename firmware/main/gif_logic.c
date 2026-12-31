// gif_logic.c: see gif_logic.h. Plain C, no allocation: tested on the Mac against Pillow (test_drawing_anim.py)
#include "gif_logic.h"
#include <string.h>

typedef struct {
    gif_t *g;
    const gif_io_t *io;
    int block;      // bytes left in this sub-block; -1: the data's end (a zero-length block) was read
    uint32_t acc;
    int bits;
} bits_t;

static int byte_in(gif_t *g, const gif_io_t *io)
{
    if (g->in_at >= g->in_n) {
        if (g->eof) return -1;
        g->in_n = io->read(io->ctx, g->in, sizeof(g->in));
        g->in_at = 0;
        if (!g->in_n) { g->eof = true; return -1; }
    }
    return g->in[g->in_at++];
}
static bool bytes_in(gif_t *g, const gif_io_t *io, uint8_t *to, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        int b = byte_in(g, io);
        if (b < 0) return false;
        if (to) to[i] = (uint8_t)b;
    }
    return true;
}
static bool skip_blocks(gif_t *g, const gif_io_t *io)   // sub-blocks to the zero-length one
{
    for (;;) {
        int n = byte_in(g, io);
        if (n < 0) return false;
        if (n == 0) return true;
        if (!bytes_in(g, io, NULL, (size_t)n)) return false;
    }
}
// the next code of size bits; -1 the data ended, -2 the file ended
static int code_in(bits_t *b, int size)
{
    while (b->bits < size) {
        if (b->block == 0) {
            int n = byte_in(b->g, b->io);
            if (n < 0) return -2;
            if (n == 0) { b->block = -1; return -1; }
            b->block = n;
        }
        if (b->block < 0) return -1;
        int c = byte_in(b->g, b->io);
        if (c < 0) return -2;
        b->block--;
        b->acc |= (uint32_t)c << b->bits;
        b->bits += 8;
    }
    int code = (int)(b->acc & ((1u << size) - 1));
    b->acc >>= size;
    b->bits -= size;
    return code;
}

static inline uint16_t to565(const uint8_t *c) { return (uint16_t)(((c[0] & 0xF8) << 8) | ((c[1] & 0xFC) << 3) | (c[2] >> 3)); }
static inline void from565(uint16_t v, uint8_t *c)
{
    c[0] = (uint8_t)(((v >> 11) & 0x1F) * 255 / 31);
    c[1] = (uint8_t)(((v >> 5) & 0x3F) * 255 / 63);
    c[2] = (uint8_t)((v & 0x1F) * 255 / 31);
}

typedef struct {
    gif_t *g;
    const gif_io_t *io;
    uint16_t *canvas;
    const uint8_t *pal;
    int frame, fx, fy, fw, fh, ti;   // ti: the transparent index, -1 none
    bool interlaced, stream, idx8;   // idx8: a streamed row as it is, a byte a pixel (io's row8)
    long done;                       // pixels placed
    int x, row;                      // in the frame: the column, and the row count so far (in decode order)
    bool stop;
} frame_t;

static int row_of(const frame_t *f, int k)   // the k-th row decoded, as a row of the frame (interlaced: 4 passes)
{
    if (!f->interlaced) return k;
    int h = f->fh, n0 = (h + 7) / 8, n1 = (h + 3) / 8, n2 = (h + 1) / 4;
    if (k < n0) return k * 8;
    k -= n0;
    if (k < n1) return 4 + k * 8;
    k -= n1;
    if (k < n2) return 2 + k * 4;
    k -= n2;
    return 1 + k * 2;
}
static void pixel(frame_t *f, int idx)
{
    if (f->stop || f->row >= f->fh) return;
    gif_t *g = f->g;
    const uint8_t *c = f->pal + 3 * idx;
    if (f->idx8) g->row[f->x] = (uint8_t)idx;
    else if (f->stream) {   // the whole canvas, in order: straight into the row
        uint8_t *p = g->row + 3 * f->x;
        if (idx == f->ti) { p[0] = (GIF_BG_RGB >> 16) & 0xFF; p[1] = (GIF_BG_RGB >> 8) & 0xFF; p[2] = GIF_BG_RGB & 0xFF; }
        else { p[0] = c[0]; p[1] = c[1]; p[2] = c[2]; }
    } else if (idx != f->ti) {
        int y = f->fy + row_of(f, f->row), x = f->fx + f->x;
        if (x < g->w && y < g->h) f->canvas[(size_t)y * g->w + x] = to565(c);
    }
    f->done++;
    if (++f->x == f->fw) {
        f->x = 0;
        if (f->stream && !(f->idx8 ? f->io->row8 : f->io->row)(f->io->ctx, f->frame, f->row, g->row)) f->stop = true;
        f->row++;
    }
}

// a code's whole string (g->stack, last first) into the rows, a piece of a row at a time
static void run8(frame_t *f, int sp)
{
    gif_t *g = f->g;
    while (sp > 0 && f->row < f->fh && !f->stop) {
        int n = f->fw - f->x < sp ? f->fw - f->x : sp;
        uint8_t *p = g->row + f->x;
        const uint8_t *s = g->stack + sp;
        for (int i = 0; i < n; i++) *p++ = *--s;
        sp -= n;
        f->done += n;
        f->x += n;
        if (f->x < f->fw) return;
        f->x = 0;
        if (!f->io->row8(f->io->ctx, f->frame, f->row, g->row)) f->stop = true;
        f->row++;
    }
}

static gif_err_t lzw(frame_t *f, int m)
{
    gif_t *g = f->g;
    if (m < 1 || m > 8) return GIF_BAD;
    bits_t b = { g, f->io, 0, 0, 0 };
    int clear = 1 << m, eoi = clear + 1, size = m + 1, next = clear + 2, old = -1, first = 0;
    for (int i = 0; i < clear; i++) { g->prefix[i] = 0; g->suffix[i] = (uint8_t)i; }
    long want = (long)f->fw * f->fh;
    for (;;) {
        int code = code_in(&b, size);
        if (code == -2) return GIF_CUT;
        if (code == -1 || code == eoi) break;
        if (code == clear) { size = m + 1; next = clear + 2; old = -1; continue; }
        if (old < 0) {
            if (code >= clear) return GIF_BAD;
            pixel(f, code);
            old = first = code;
            continue;
        }
        int in = code, sp = 0;
        if (code >= next) {
            if (code > next) return GIF_BAD;
            g->stack[sp++] = (uint8_t)first;
            code = old;
        }
        while (code >= clear) {
            if (sp >= (int)sizeof(g->stack) - 1) return GIF_BAD;
            g->stack[sp++] = g->suffix[code];
            code = g->prefix[code];
        }
        first = code;
        g->stack[sp++] = (uint8_t)first;
        if (next < 4096) {
            g->prefix[next] = (uint16_t)old;
            g->suffix[next] = (uint8_t)first;
            next++;
            if (next == (1 << size) && size < 12) size++;
        }
        old = in;
        if (f->idx8) run8(f, sp);
        else while (sp) pixel(f, g->stack[--sp]);
        if (f->stop) return GIF_STOPPED;
        if (f->done >= want) break;   // the rest (an eoi, padding) is skipped below
    }
    while (f->row < f->fh && !f->stop) pixel(f, f->ti >= 0 ? f->ti : 0);   // cut short: the rest as nothing drawn
    if (f->stop) return GIF_STOPPED;
    if (b.block > 0 && !bytes_in(g, f->io, NULL, (size_t)b.block)) return GIF_CUT;
    if (b.block >= 0 && !skip_blocks(g, f->io)) return GIF_CUT;
    return GIF_OK;
}

gif_err_t gif_decode(gif_t *g, const gif_io_t *io, uint16_t *canvas, int max_frames)
{
    uint8_t h[13];
    g->in_n = g->in_at = 0;
    g->eof = false;
    g->frames = 0;
    if (!bytes_in(g, io, h, 13)) return GIF_CUT;
    if (!gif_magic(h, 6)) return GIF_BAD;
    g->w = h[6] | h[7] << 8;
    g->h = h[8] | h[9] << 8;
    if (!g->w || !g->h) return GIF_BAD;
    if (g->w > GIF_MAX_SIDE || g->h > GIF_MAX_SIDE) return GIF_TOO_BIG;
    memset(g->gpal, 0, sizeof(g->gpal));
    if ((h[10] & 0x80) && !bytes_in(g, io, g->gpal, 3u * (2u << (h[10] & 7)))) return GIF_CUT;
    if (max_frames > GIF_MAX_FRAMES) max_frames = GIF_MAX_FRAMES;
    uint16_t bg565 = (uint16_t)(((GIF_BG_RGB >> 8) & 0xF800) | ((GIF_BG_RGB >> 5) & 0x07E0) | ((GIF_BG_RGB & 0xFF) >> 3));
    if (canvas) for (long i = 0; i < (long)g->w * g->h; i++) canvas[i] = bg565;
    int disposal = 0, ti = -1, delay = 0, prev_disposal = 2;   // (before the first frame: the background)
    while (g->frames < max_frames) {
        int b = byte_in(g, io);
        if (b < 0) return g->frames ? GIF_OK : GIF_CUT;   // no trailer: what came is kept
        if (b == 0x3B) return g->frames ? GIF_OK : GIF_BAD;
        if (b == 0x21) {
            int label = byte_in(g, io);
            if (label < 0) return GIF_CUT;
            if (label == 0xF9) {
                uint8_t e[6];
                if (!bytes_in(g, io, e, 6)) return GIF_CUT;   // size 4, flags, delay (2), index, terminator
                if (e[0] != 4 || e[5] != 0) return GIF_BAD;
                disposal = (e[1] >> 2) & 7;
                ti = (e[1] & 1) ? e[4] : -1;
                delay = (e[2] | e[3] << 8) * 10;
            } else if (!skip_blocks(g, io)) return GIF_CUT;
            continue;
        }
        if (b != 0x2C) return g->frames ? GIF_OK : GIF_BAD;
        uint8_t d[9];
        if (!bytes_in(g, io, d, 9)) return GIF_CUT;
        frame_t f = { .g = g, .io = io, .canvas = canvas, .frame = g->frames, .ti = ti };
        f.fx = d[0] | d[1] << 8;
        f.fy = d[2] | d[3] << 8;
        f.fw = d[4] | d[5] << 8;
        f.fh = d[6] | d[7] << 8;
        f.interlaced = d[8] & 0x40;
        if (!f.fw || !f.fh || f.fw > GIF_MAX_SIDE || f.fh > GIF_MAX_SIDE) return GIF_BAD;
        f.pal = g->gpal;
        if (d[8] & 0x80) {
            if (!bytes_in(g, io, g->lpal, 3u * (2u << (d[8] & 7)))) return GIF_CUT;
            f.pal = g->lpal;
        }
        bool full = f.fx == 0 && f.fy == 0 && f.fw == g->w && f.fh == g->h;
        bool under_bg = prev_disposal == 2 || g->frames == 0;
        f.stream = !canvas && full && !f.interlaced && (ti < 0 || under_bg);
        if (!canvas && !f.stream) return GIF_NEEDS_CANVAS;
        int m = byte_in(g, io);
        if (m < 0) return GIF_CUT;
        int ms = delay < 20 ? 100 : delay;   // (browsers do the same with 0 and 10 ms)
        g->delay_ms[g->frames] = ms;
        if (!io->frame_begin(io->ctx, g->frames, g->w, g->h, ms)) return GIF_STOPPED;
        f.idx8 = f.stream && io->palette && io->row8;
        if (f.idx8) {
            if (f.pal == g->gpal) memcpy(g->lpal, g->gpal, sizeof(g->lpal));   // (the file's own stays as it is)
            f.pal = g->lpal;
            if (ti >= 0) { g->lpal[3 * ti] = (GIF_BG_RGB >> 16) & 0xFF; g->lpal[3 * ti + 1] = (GIF_BG_RGB >> 8) & 0xFF; g->lpal[3 * ti + 2] = GIF_BG_RGB & 0xFF; }
            if (!io->palette(io->ctx, g->frames, g->lpal)) return GIF_STOPPED;
        }
        gif_err_t r = lzw(&f, m);
        if (r != GIF_OK) return r;
        if (canvas) {   // the whole canvas out, then the frame disposed of (3, back to the one before: as 1, kept)
            for (int y = 0; y < g->h; y++) {
                for (int x = 0; x < g->w; x++) from565(canvas[(size_t)y * g->w + x], g->row + 3 * x);
                if (!io->row(io->ctx, g->frames, y, g->row)) return GIF_STOPPED;
            }
            if (disposal == 2)
                for (int y = f.fy; y < f.fy + f.fh && y < g->h; y++)
                    for (int x = f.fx; x < f.fx + f.fw && x < g->w; x++) canvas[(size_t)y * g->w + x] = bg565;
        }
        if (!io->frame_end(io->ctx, g->frames)) return GIF_STOPPED;
        g->frames++;
        prev_disposal = disposal;
        disposal = 0, ti = -1, delay = 0;   // (a graphic control block covers the one image after it)
    }
    return GIF_OK;
}

const char *gif_err_text(gif_err_t e)
{
    switch (e) {
    case GIF_OK: return "ok";
    case GIF_BAD: return "not a GIF we can read";
    case GIF_CUT: return "cut short";
    case GIF_TOO_BIG: return "too big";
    case GIF_NEEDS_CANVAS: return "needs a canvas";
    case GIF_STOPPED: return "stopped";
    }
    return "?";
}

bool gif_magic(const uint8_t *p, size_t n)
{
    return p && n >= 6 && !memcmp(p, "GIF8", 4) && (p[4] == '7' || p[4] == '9') && p[5] == 'a';
}
