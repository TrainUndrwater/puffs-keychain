// vplay.c: Pal video (test): H.264 clips streamed from the card, one access unit at a
// (the header, vplay.h, describes how it is used)
#include "vplay.h"
#include <stddef.h>
#include "sdkconfig.h"

#if CONFIG_PUFFS_VIDEO_PALS
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_h264_dec.h"
#include "esp_h264_dec_sw.h"

static const char *TAG = "vplay";
#define BUF_CAP (128 * 1024)   // a key frame at 288 px is ~25 KB; read 16 KB at a time

struct vplay {
    int fd;
    esp_h264_dec_handle_t dec;
    uint8_t *buf;          // PSRAM: the stream, read in pieces
    size_t pos, len;       // unread data is buf[pos..len)
    bool eof;
    int16_t *xmap, *ymap;  // output pixel -> source pixel
    int map_w, map_h, src_n;
    int dec_us, conv_us;
};

static bool fill(vplay_t *v)
{
    if (v->eof) return false;
    if (v->pos > 0) {   // keep the unread part at the front
        memmove(v->buf, v->buf + v->pos, v->len - v->pos);
        v->len -= v->pos;
        v->pos = 0;
    }
    size_t room = BUF_CAP - v->len;
    if (room == 0) return false;
    ssize_t n = read(v->fd, v->buf + v->len, room < 16384 ? room : 16384);
    if (n <= 0) { v->eof = true; return false; }
    v->len += n;
    return true;
}

// Next access unit boundary: the start code of the next AUD (nal type 9),
// searched from just past the current one.
static size_t next_aud(const vplay_t *v, size_t from)
{
    const uint8_t *b = v->buf;
    for (size_t i = from; i + 4 <= v->len; i++) {
        if (b[i] == 0 && b[i + 1] == 0 && b[i + 2] == 1 && (b[i + 3] & 0x1F) == 9)
            return (i > from && b[i - 1] == 0) ? i - 1 : i;
    }
    return 0;
}

vplay_t *vplay_open(const char *path)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    vplay_t *v = heap_caps_calloc(1, sizeof(*v), MALLOC_CAP_SPIRAM);
    if (!v) { close(fd); return NULL; }
    v->fd = fd;
    v->buf = heap_caps_malloc(BUF_CAP, MALLOC_CAP_SPIRAM);
    esp_h264_dec_cfg_sw_t cfg = { .pic_type = ESP_H264_RAW_FMT_I420 };
    size_t before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    if (!v->buf || esp_h264_dec_sw_new(&cfg, &v->dec) != ESP_H264_ERR_OK || esp_h264_dec_open(v->dec) != ESP_H264_ERR_OK) {
        ESP_LOGW(TAG, "%s: decoder didn't start", path);
        vplay_close(v);
        return NULL;
    }
    ESP_LOGI(TAG, "%s: decoder uses %d KB of internal RAM", path,
             (int)(before - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)) / 1024);
    return v;
}

void vplay_close(vplay_t *v)
{
    if (!v) return;
    if (v->dec) { esp_h264_dec_close(v->dec); esp_h264_dec_del(v->dec); }
    if (v->fd >= 0) close(v->fd);
    heap_caps_free(v->buf);
    heap_caps_free(v->xmap);
    heap_caps_free(v->ymap);
    heap_caps_free(v);
}

int vplay_last_decode_us(const vplay_t *v) { return v ? v->dec_us : 0; }
int vplay_last_convert_us(const vplay_t *v) { return v ? v->conv_us : 0; }

static bool maps(vplay_t *v, int n, int w, int h)
{
    if (v->src_n == n && v->map_w == w && v->map_h == h) return true;
    heap_caps_free(v->xmap);
    heap_caps_free(v->ymap);
    v->xmap = heap_caps_malloc(w * sizeof(int16_t), MALLOC_CAP_INTERNAL);   // small, read every pixel
    v->ymap = heap_caps_malloc(h * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!v->xmap || !v->ymap) return false;
    for (int x = 0; x < w; x++) v->xmap[x] = x * n / w;
    for (int y = 0; y < h; y++) v->ymap[y] = y * n / h;
    v->src_n = n; v->map_w = w; v->map_h = h;
    return true;
}

static inline uint16_t rgb565(int y, int u, int v)
{
    // BT.601 limited range; near-black is pixels off on the AMOLED
    if (y < 20) return 0;
    int c = (y - 16) * 298, d = u - 128, e = v - 128;
    int r = (c + 409 * e + 128) >> 8, g = (c - 100 * d - 208 * e + 128) >> 8, b = (c + 516 * d + 128) >> 8;
    r = r < 0 ? 0 : r > 255 ? 255 : r;
    g = g < 0 ? 0 : g > 255 ? 255 : g;
    b = b < 0 ? 0 : b > 255 ? 255 : b;
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static void convert(vplay_t *v, const uint8_t *i420, int n, uint16_t *dst, int w, int h)
{
    const uint8_t *Y = i420, *U = i420 + n * n, *V = U + (n / 2) * (n / 2);
    const int16_t *xm = v->xmap;
    int last_sy = -1;
    uint16_t *last_row = NULL;
    for (int y = 0; y < h; y++) {
        int sy = v->ymap[y];
        uint16_t *row = dst + (size_t)y * w;
        if (sy == last_sy) { memcpy(row, last_row, w * 2); continue; }   // repeated source row
        const uint8_t *yr = Y + sy * n, *ur = U + (sy / 2) * (n / 2), *vr = V + (sy / 2) * (n / 2);
        for (int x = 0; x < w; x++) {
            int sx = xm[x];
            row[x] = rgb565(yr[sx], ur[sx / 2], vr[sx / 2]);
        }
        last_sy = sy;
        last_row = row;
    }
}

bool vplay_frame(vplay_t *v, uint16_t *dst, int w, int h)
{
    for (int tries = 0; tries < 4; tries++) {
        // make sure one whole access unit is in the buffer
        size_t end;
        while (!(end = next_aud(v, v->pos + 4))) {
            if (!fill(v)) break;
        }
        if (!end) {
            if (v->pos >= v->len) {   // end of clip: back to the start (it opens with a key frame)
                lseek(v->fd, 0, SEEK_SET);
                v->pos = v->len = 0;
                v->eof = false;
                if (!fill(v)) return false;
                continue;
            }
            end = v->len;   // the last access unit runs to the end of the file
        }
        esp_h264_dec_in_frame_t in = { .raw_data = { .buffer = v->buf + v->pos, .len = end - v->pos } };
        esp_h264_dec_out_frame_t out = {0};
        int64_t t0 = esp_timer_get_time();
        bool pic = false;
        while (in.raw_data.len > 0) {
            if (esp_h264_dec_process(v->dec, &in, &out) != ESP_H264_ERR_OK) {
                ESP_LOGW(TAG, "decode error");
                v->pos = end;
                return false;
            }
            if (out.out_size) pic = true;
            if (in.consume == 0) break;
            in.raw_data.buffer += in.consume;
            in.raw_data.len -= in.consume;
        }
        v->pos = end;
        v->dec_us = (int)(esp_timer_get_time() - t0);
        if (!pic) continue;   // headers only: go on to the picture
        int n = 0;
        while ((size_t)(n + 16) * (n + 16) * 3 / 2 <= out.out_size) n += 16;   // square, a multiple of 16
        if (n == 0 || (size_t)n * n * 3 / 2 != out.out_size || !maps(v, n, w, h)) return false;
        t0 = esp_timer_get_time();
        convert(v, out.outbuf, n, dst, w, h);
        v->conv_us = (int)(esp_timer_get_time() - t0);
        return true;
    }
    return false;
}

#else
vplay_t *vplay_open(const char *path) { (void)path; return NULL; }
bool vplay_frame(vplay_t *v, uint16_t *dst, int w, int h) { (void)v; (void)dst; (void)w; (void)h; return false; }
void vplay_close(vplay_t *v) { (void)v; }
int vplay_last_decode_us(const vplay_t *v) { (void)v; return 0; }
int vplay_last_convert_us(const vplay_t *v) { (void)v; return 0; }
#endif
