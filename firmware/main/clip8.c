// clip8.c: see clip8.h
#include "clip8.h"
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "calm_call_logic.h"
#include "clip8_logic.h"
#include "iram_logic.h"
#include "live.h"

#define BUF_BYTES 8192   // (a multiple of the card's 512-byte sector, as is half of it)
static uint8_t *buf_take(size_t *cap)
{
    int st = live_mem_state();
    size_t n = calm_iram_take_ok(calm_call_live(st)) ? BUF_BYTES : BUF_BYTES / 2;
    uint8_t *b = NULL;
    if (!calm_connecting(st) && iram_room(heap_caps_get_free_size(MALLOC_CAP_INTERNAL), heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                                          n, IRAM_BOUNCE_FLOOR))
        b = heap_caps_malloc(n, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!b) b = heap_caps_aligned_alloc(64, n, MALLOC_CAP_SPIRAM);
    *cap = b ? n : 0;
    return b;
}
// Reading: a talk began since it was taken: the big one goes back first (its connecting needs the room), a small one is taken
static void buf_fit(uint8_t **b, size_t *cap)
{
    if (*b && *cap == BUF_BYTES && !calm_iram_take_ok(calm_call_live(live_mem_state()))) { heap_caps_free(*b); *b = NULL; *cap = 0; }
    if (!*b) *b = buf_take(cap);
}

// Writing, the buffer is PSRAM's (31 Dec): the SD card's driver takes its own from internal RAM for each write and gives it back, as
// many commands as before. One held here through a whole drawing lay beside the driver's for each piece of the GIF read and for the
// still written, 8 + 8 KB (4 + 4 in a talk)
bool clip8_out_open(clip8_out_t *o, const char *path)
{
    if (!o->buf) o->cap = (o->buf = heap_caps_aligned_alloc(64, BUF_BYTES, MALLOC_CAP_SPIRAM)) ? BUF_BYTES : 0;
    o->n = 0;
    o->fd = o->buf ? open(path, O_WRONLY | O_CREAT | O_TRUNC, 0664) : -1;
    o->bad = o->fd < 0;
    return !o->bad;
}
static void flush(clip8_out_t *o)
{
    if (o->n && write(o->fd, o->buf, o->n) != (ssize_t)o->n) o->bad = true;
    o->n = 0;
}
bool clip8_out_put(clip8_out_t *o, const void *p, size_t n)
{
    const uint8_t *b = p;
    while (n && !o->bad) {
        size_t k = o->cap - o->n < n ? o->cap - o->n : n;
        memcpy(o->buf + o->n, b, k);
        o->n += k;
        b += k;
        n -= k;
        if (o->n == o->cap) flush(o);
    }
    return !o->bad;
}
bool clip8_out_close(clip8_out_t *o)
{
    if (o->fd < 0) return false;
    if (!o->bad) flush(o);
    if (close(o->fd) != 0) o->bad = true;
    o->fd = -1;
    return !o->bad;
}
void clip8_out_free(clip8_out_t *o)
{
    if (o->fd >= 0) close(o->fd);
    o->fd = -1;
    heap_caps_free(o->buf);
    o->buf = NULL;
    o->cap = o->n = 0;
}

static clip8_t *s_c;     // ~4.7 KB, PSRAM
static uint8_t *s_buf;
static size_t s_cap;
bool clip8_read(const char *path, uint16_t *px, int side, bool (*stop)(void *), void *arg, int *read_us, int *draw_us)
{
    if (side <= 0 || side > CLIP8_SIDE) return false;
    if (!s_c) s_c = heap_caps_malloc(sizeof(*s_c), MALLOC_CAP_SPIRAM);
    buf_fit(&s_buf, &s_cap);
    int fd = s_c && s_buf ? open(path, O_RDONLY) : -1;
    if (fd < 0) return false;
    clip8_begin(s_c, px, side);
    bool ok = true;
    while (ok && !clip8_whole(s_c)) {
        if (stop && stop(arg)) { ok = false; break; }
        int64_t t0 = esp_timer_get_time();
        ssize_t k = read(fd, s_buf, s_cap);
        int64_t t1 = esp_timer_get_time();
        ok = k > 0 && clip8_feed(s_c, s_buf, (size_t)k);
        *read_us += (int)(t1 - t0);
        *draw_us += (int)(esp_timer_get_time() - t1);
    }
    close(fd);
    return ok;
}
void clip8_read_free(void)
{
    heap_caps_free(s_buf);
    s_buf = NULL;
    s_cap = 0;
    heap_caps_free(s_c);
    s_c = NULL;
}
