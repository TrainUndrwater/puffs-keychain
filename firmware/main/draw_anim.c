// draw_anim.c: see draw_anim.h
#include "draw_anim.h"
#include "gif_logic.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "esp_heap_caps.h"
#include "esp_jpeg_enc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "draw_anim";
#define OUT_CAP  (120 * 1024)   // a frame's JPEG at most (the player reads up to 128 KB: camplay JPG_MAX)
#define QUALITY  72

typedef struct {
    FILE *in;
    const char *dir, *still;
    jpeg_enc_handle_t enc;
    uint8_t *blk, *out;
    int bs, lines, w, h, k;      // block bytes, lines a block, the canvas, lines in the block now
    int frame, outn;
    jpeg_error_t err;
    draw_anim_t *r;
    unsigned low;
    int64_t t_read, t_enc, t_write, t_yield;   // us
    int64_t t0, last_yield;
    draw_anim_first_fn first;
    void *arg;
} ctx_t;
#define YIELD_EVERY_US 20000   // a tick's rest after this much work (each block yielded before: 29 a frame, each a wait
                               // behind the face's frame decode, a higher priority on the same core)

#define READ_BUF (32 * 1024)   // the GIF read 32 KB at a time from the card, not 128 bytes (newlib's own)
static size_t rd(void *cv, uint8_t *b, size_t n)
{
    ctx_t *c = cv;
    int64_t t = esp_timer_get_time();
    size_t k = fread(b, 1, n, c->in);
    c->t_read += esp_timer_get_time() - t;
    return k;
}

static void low_mark(ctx_t *c)
{
    unsigned f = (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024);
    if (f < c->low) c->low = f;
}
static bool begin(void *cv, int frame, int w, int h, int ms)
{
    ctx_t *c = cv;
    c->frame = frame;
    if (frame == 0) c->r->gap_ms = ms;
    jpeg_enc_config_t cfg = DEFAULT_JPEG_ENC_CONFIG();
    cfg.width = w;
    cfg.height = h;
    cfg.src_type = JPEG_PIXEL_FORMAT_RGB888;
    cfg.subsampling = JPEG_SUBSAMPLE_420;
    cfg.quality = QUALITY;
    if (jpeg_enc_open(&cfg, &c->enc) != JPEG_ERR_OK) { c->enc = NULL; c->r->why = "the JPEG encoder wouldn't open"; return false; }
    int bs = jpeg_enc_get_block_size(c->enc);
    if (bs <= 0 || bs % (w * 3)) { c->r->why = "an odd encoder block"; return false; }
    if (!c->blk || bs != c->bs) {
        heap_caps_free(c->blk);
        c->blk = heap_caps_aligned_alloc(16, bs, MALLOC_CAP_SPIRAM);
        c->bs = bs;
    }
    if (!c->blk) { c->r->why = "no room for the encoder's block"; return false; }
    c->lines = bs / (w * 3);
    c->w = w;
    c->h = h;
    c->k = 0;
    c->outn = 0;
    c->err = JPEG_ERR_OK;
    return true;
}
static bool flush_block(ctx_t *c)
{
    for (int i = c->k; i < c->lines; i++) memcpy(c->blk + i * c->w * 3, c->blk + (c->k - 1) * c->w * 3, c->w * 3);   // the last one again
    int64_t t = esp_timer_get_time();
    c->err = jpeg_enc_process_with_block(c->enc, c->blk, c->bs, c->out, OUT_CAP, &c->outn);
    int64_t t2 = esp_timer_get_time();
    c->t_enc += t2 - t;
    c->k = 0;
    low_mark(c);
    if (t2 - c->last_yield >= YIELD_EVERY_US) {   // the call, the screen and Wi-Fi first, every 20 ms of work
        vTaskDelay(1);
        c->last_yield = esp_timer_get_time();
        c->t_yield += c->last_yield - t2;
    }
    if (c->err < JPEG_ERR_OK) { c->r->why = "a frame too big for its JPEG"; return false; }
    return true;
}
static bool row(void *cv, int frame, int y, const uint8_t *rgb)
{
    ctx_t *c = cv;
    (void)frame;
    (void)y;
    memcpy(c->blk + c->k * c->w * 3, rgb, c->w * 3);
    if (++c->k == c->lines) return flush_block(c);
    return true;
}
static bool write_file(const char *p, const uint8_t *b, int n)
{
    char tmp[96];
    snprintf(tmp, sizeof(tmp), "%s.part", p);
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fwrite(b, 1, n, f) == (size_t)n;
    ok = fclose(f) == 0 && ok;
    if (ok) { unlink(p); ok = rename(tmp, p) == 0; }
    if (!ok) unlink(tmp);
    return ok;
}
static bool end(void *cv, int frame)
{
    ctx_t *c = cv;
    bool ok = c->k == 0 || flush_block(c);
    if (c->enc) jpeg_enc_close(c->enc);
    c->enc = NULL;
    if (!ok) return false;
    if (c->err != JPEG_ERR_OK || c->outn <= 4) { c->r->why = "a frame's JPEG didn't finish"; return false; }
    char p[96];
    snprintf(p, sizeof(p), "%s/%02d.jpg", c->dir, frame);
    int64_t t = esp_timer_get_time();
    bool wrote = write_file(p, c->out, c->outn) && (frame != 0 || write_file(c->still, c->out, c->outn));
    c->t_write += esp_timer_get_time() - t;
    if (!wrote) {
        c->r->why = "couldn't write it to the SD card";
        return false;
    }
    c->r->frames = frame + 1;
    if (frame == 0) {
        c->r->first_ms = (int)((esp_timer_get_time() - c->t0) / 1000);
        if (c->first) {   // the still is shown now; the rest are made behind it
            int64_t t1 = esp_timer_get_time();
            c->first(c->arg);
            c->r->first_cb_ms = (int)((esp_timer_get_time() - t1) / 1000);
            c->last_yield = esp_timer_get_time();
        }
    }
    return true;
}

void draw_anim_remove(const char *dir)
{
    char p[96];
    for (int i = 0; i < GIF_MAX_FRAMES; i++) {
        snprintf(p, sizeof(p), "%s/%02d.jpg", dir, i);
        unlink(p);
    }
    snprintf(p, sizeof(p), "%s/done", dir);
    unlink(p);
    snprintf(p, sizeof(p), "%s/" DRAW_ANIM_GIF, dir);
    unlink(p);
    rmdir(dir);
}

bool draw_anim_convert(const char *gif_path, const char *dir, const char *still_path, draw_anim_t *out,
                       draw_anim_first_fn first, void *arg)
{
    int64_t t0 = esp_timer_get_time();
    *out = (draw_anim_t){ .why = "" };
    ctx_t c = { .dir = dir, .still = still_path, .r = out, .low = (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                .t0 = t0, .last_yield = t0, .first = first, .arg = arg };
    gif_t *g = heap_caps_malloc(sizeof(gif_t), MALLOC_CAP_SPIRAM);
    c.out = heap_caps_malloc(OUT_CAP, MALLOC_CAP_SPIRAM);
    c.in = fopen(gif_path, "rb");
    char *vbuf = c.in ? heap_caps_malloc(READ_BUF, MALLOC_CAP_SPIRAM) : NULL;
    if (vbuf) setvbuf(c.in, vbuf, _IOFBF, READ_BUF);
    uint16_t *canvas = NULL;
    gif_err_t e = GIF_BAD;
    if (!g || !c.out) out->why = "no room to convert it";
    else if (!c.in) out->why = "its GIF isn't on the SD card";
    else {
        draw_anim_remove(dir);   // (a stale one by that name)
        mkdir(dir, 0775);
        gif_io_t io = { rd, begin, row, end, &c };
        e = gif_decode(g, &io, NULL, GIF_MAX_FRAMES);
        if (e == GIF_NEEDS_CANVAS && out->frames == 0) {   // not as OpenAI sends them: once more, with a canvas
            canvas = heap_caps_malloc((size_t)g->w * g->h * 2, MALLOC_CAP_SPIRAM);
            if (canvas && fseek(c.in, 0, SEEK_SET) == 0) e = gif_decode(g, &io, canvas, GIF_MAX_FRAMES);
            else out->why = "no room for its canvas";
        }
        out->w = g->w;
        out->h = g->h;
        if (e != GIF_OK && !*out->why) out->why = gif_err_text(e);
        if (c.enc) jpeg_enc_close(c.enc);
    }
    if (c.in) fclose(c.in);
    heap_caps_free(vbuf);   // (after the close: it was the file's buffer)
    heap_caps_free(canvas);
    heap_caps_free(c.blk);
    heap_caps_free(c.out);
    heap_caps_free(g);
    if (out->frames > 0) {   // whole, or short: what's there plays
        char p[96], d[48];
        snprintf(p, sizeof(p), "%s/done", dir);
        int n = snprintf(d, sizeof(d), "%lld %d %d\n", (long long)time(NULL), out->frames, out->gap_ms ? out->gap_ms : 200);
        if (!write_file(p, (const uint8_t *)d, n)) out->frames = 0, out->why = "couldn't write it to the SD card";
    }
    if (out->frames == 0) draw_anim_remove(dir);
    out->ms = (int)((esp_timer_get_time() - t0) / 1000) - out->first_cb_ms;   // the converting alone
    out->psram_low_kb = c.low;
    out->read_ms = (int)(c.t_read / 1000);
    out->enc_ms = (int)(c.t_enc / 1000);
    out->write_ms = (int)(c.t_write / 1000);
    out->yield_ms = (int)(c.t_yield / 1000);
    ESP_LOGI(TAG, "%d frames in %d ms%s%s", out->frames, out->ms, *out->why ? ": " : "", out->why);
    return out->frames > 0;
}
