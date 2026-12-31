#include "cam_alert_logic.h"
#include <ctype.h>
#include <string.h>

bool cam_alert_may_show(bool awake, bool home, bool busy, bool music, bool panel)
{
    return awake && home && !busy && !music && !panel;
}

bool cam_alert_id_ok(const char *id)
{
    size_t len = id ? strlen(id) : 0;
    if (len == 0 || len > 20) return false;
    for (size_t i = 0; i < len; i++)
        if (!isalnum((unsigned char)id[i])) return false;
    return true;
}

bool cam_alert_parse(const char *what, char *id, size_t n)
{
    if (!what || !id || n < 2 || strncmp(what, "camera ", 7)) return false;
    const char *s = what + 7;
    if (!cam_alert_id_ok(s) || strlen(s) >= n) return false;
    memcpy(id, s, strlen(s) + 1);
    return true;
}

bool cam_quiet_hours(bool clock_set, int hour, int min)
{
    if (!clock_set) return true;   // unknown time: the safe side
    int m = hour * 60 + min;
    return m >= CAM_QUIET_FROM || m < CAM_QUIET_TO;
}

cam_wifi_t cam_rest_wifi(bool on_battery, int stage, bool quiet, bool wifi_off_rest)
{
    if (!on_battery || stage == CAM_STAGE_AWAKE) return CAM_WIFI_ON;
    if (quiet) return CAM_WIFI_NIGHT;
    if (stage == CAM_STAGE_ZZZ && !wifi_off_rest) return CAM_WIFI_ON;
    return CAM_WIFI_CHECK;
}

int cam_alert_ring_deg(int64_t shown_ms, int total_ms)
{
    if (total_ms <= 0 || shown_ms >= total_ms) return 0;
    if (shown_ms <= 0) return 360;
    return (int)((int64_t)360 * (total_ms - shown_ms) / total_ms);
}

cam_pending_t cam_alert_pending(bool awake, bool on_battery, bool wake_asked, int64_t age_ms)
{
    if (awake) return CAM_TRY;
    if (!wake_asked) return CAM_WAKE;   // on battery too (18 Dec)
    if (age_ms <= CAM_ALERT_WAIT_MS) return CAM_WAIT;
    // asked to wake and it didn't: the card only (on battery: still shows if you wake it soon)
    return on_battery && age_ms <= CAM_ALERT_LATE_MS ? CAM_WAIT : CAM_DROP;
}

bool camplay_idle_release_due(bool clip_on, long long idle_ms)
{
    return !clip_on && idle_ms >= CAMPLAY_IDLE_MS;
}

const char *camcard_ready_word(float shown, bool hidden)
{
    if (hidden || shown <= 0.0f) return "ready before Messages showed";
    if (shown < 1.0f) return "Messages sliding in (the card may have been dark)";
    return "Messages already open (the card was dark till now)";
}

void cam_still_into(uint16_t *out, const uint16_t *px)
{
    const int S = CAM_STILL_PX, D = CAM_ALERT_PX;
    for (int y = 0; y < D; y++) {
        int fy = y * (S - 1) * 256 / (D - 1), y0 = fy >> 8, wy = fy & 255, y1 = y0 + 1 < S ? y0 + 1 : y0;
        const uint16_t *r0 = px + y0 * S, *r1 = px + y1 * S;
        uint16_t *o = out + y * D;
        for (int x = 0; x < D; x++) {
            int fx = x * (S - 1) * 256 / (D - 1), x0 = fx >> 8, wx = fx & 255, x1 = x0 + 1 < S ? x0 + 1 : x0;
            uint32_t a = r0[x0], b = r0[x1], c = r1[x0], d = r1[x1];
            int w00 = (256 - wx) * (256 - wy), w01 = wx * (256 - wy), w10 = (256 - wx) * wy, w11 = wx * wy;
            uint32_t R = ((a >> 11) * w00 + (b >> 11) * w01 + (c >> 11) * w10 + (d >> 11) * w11) >> 16;
            uint32_t G = (((a >> 5) & 63) * w00 + ((b >> 5) & 63) * w01 + ((c >> 5) & 63) * w10 + ((d >> 5) & 63) * w11) >> 16;
            uint32_t B = ((a & 31) * w00 + (b & 31) * w01 + (c & 31) * w10 + (d & 31) * w11) >> 16;
            o[x] = (uint16_t)(R << 11 | G << 5 | B);
        }
    }
}

int cam_fold_at(float v, int cx, int cy, int *x, int *y, int *h)
{
    v = v < 0 ? 0 : v > 1 ? 1 : v;
    int w = (int)(CAM_ALERT_PX + (MEDIA_BUBBLE_IW - CAM_ALERT_PX) * v + 0.5f);   // lands on the bubble (22 Dec)
    *h = (int)(CAM_ALERT_PX + (MEDIA_BUBBLE_H - CAM_ALERT_PX) * v + 0.5f);
    *x = (int)(233 + (cx - 233) * v + 0.5f) - w / 2;
    *y = (int)(233 + (cy - 233) * v + 0.5f) - *h / 2;
    return w;
}

// One screen row of the move, pixels x0..x1 into d: Messages' picture (sheet: its row, from screen x 0; NULL: black)
// with the video over it (the still at w x h from vx, vy, cropped as cam_fold_px). Written once each, into LVGL's own
// draw buffer.
void cam_fold_row(uint16_t *d, int x0, int x1, int y, const uint16_t *sheet, const uint16_t *still, int vx, int vy, int w, int h)
{
    int a = x1 + 1, b = x1 + 1;   // the video's pixels in this row: a..b-1
    if (still && y >= vy && y < vy + h) {
        a = vx < x0 ? x0 : vx > x1 + 1 ? x1 + 1 : vx;
        b = vx + w < a ? a : vx + w > x1 + 1 ? x1 + 1 : vx + w;
    }
    if (sheet) {
        memcpy(d, sheet + x0, (size_t)(a - x0) * 2);
        memcpy(d + (b - x0), sheet + b, (size_t)(x1 + 1 - b) * 2);
    } else {
        memset(d, 0, (size_t)(a - x0) * 2);
        memset(d + (b - x0), 0, (size_t)(x1 + 1 - b) * 2);
    }
    if (b <= a) return;
    const uint16_t *s = still + (size_t)((y - vy + (w - h) / 2) * CAM_STILL_PX / w) * CAM_STILL_PX;
    uint32_t step = ((uint32_t)CAM_STILL_PX << 16) / w, fx = step * (uint32_t)(a - vx);
    for (uint16_t *p = d + (a - x0), *end = d + (b - x0); p < end; fx += step) *p++ = s[fx >> 16];
}

void cam_fold_px(uint16_t *out, const uint16_t *still, int w, int h)
{
    uint32_t step = ((uint32_t)CAM_STILL_PX << 16) / w;
    int was = -1, off = (w - h) / 2;   // the still scaled to w square, its middle h rows (w >= h all the way)
    for (int y = 0; y < h; y++) {
        uint16_t *d = out + (size_t)y * CAM_ALERT_PX;
        int sy = (y + off) * CAM_STILL_PX / w;
        if (sy == was) { memcpy(d, d - CAM_ALERT_PX, w * 2); continue; }   // the same line again
        was = sy;
        const uint16_t *s = still + (size_t)sy * CAM_STILL_PX;
        uint32_t fx = 0;
        for (int x = 0; x < w; x++, fx += step) d[x] = s[fx >> 16];
    }
}

// How much of pixel x, y the circle round cx, cy (radius r) covers, 0..255; all in whole pixels
static uint8_t corner_alpha(int x, int y, int cx, int cy, int r)
{
    // in eighths of a pixel
    long c = 8L * cx, e = 8L * cy, r2 = 64L * r * r;
    long x0 = 8L * x, y0 = 8L * y, x1 = x0 + 8, y1 = y0 + 8;
    long fx = (x0 - c) * (x0 - c) > (x1 - c) * (x1 - c) ? x0 : x1, fy = (y0 - e) * (y0 - e) > (y1 - e) * (y1 - e) ? y0 : y1;
    if ((fx - c) * (fx - c) + (fy - e) * (fy - e) <= r2) return 255;   // the corner furthest out is in: all of it is
    long nx = c < x0 ? x0 : c > x1 ? x1 : c, ny = e < y0 ? y0 : e > y1 ? y1 : e;
    if ((nx - c) * (nx - c) + (ny - e) * (ny - e) >= r2) return 0;     // the nearest point is out: none of it is
    int in = 0;
    for (int j = 0; j < 4; j++)
        for (int i = 0; i < 4; i++) {
            long dx = x0 + 2 * i + 1 - c, dy = y0 + 2 * j + 1 - e;
            in += dx * dx + dy * dy <= r2;
        }
    return (uint8_t)(in * 255 / 16);
}

bool bubble_tail_inside(float x, float y, float r, float out, float up, float lap)
{
    if (y < 0 || y > r) return false;
    // squared-off corner: only the bit outside the bubble's own rounded corner (lap px of overlap so no seam shows)
    if (x >= -r && x <= 0) return (x + r) * (x + r) + (y - r) * (y - r) > (r - lap) * (r - lap);
    const float ht = up < r ? up : r;
    if (x < 0 || x > out || y > ht) return false;
    // concave edge: outside a circle tangent to the side at (0, ht) through the tip (out, 0)
    float cx = (out * out + ht * ht) / (2 * out), cy = ht;
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) > cx * cx;
}

static uint8_t rounded_alpha(int x, int y, int w, int h, int r)   // the rounded rectangle w x h
{
    if (x < 0 || y < 0 || x >= w || y >= h) return 0;
    bool cx = x < r || x >= w - r, cy = y < r || y >= h - r;
    if (!cx || !cy) return 255;   // between the corners: all in
    return corner_alpha(x, y, x < r ? r : w - r, y < r ? r : h - r, r);
}

uint8_t media_bubble_alpha(int x, int y, int iw, int h, int r, int tail, int up)
{
    if (tail < 0) { tail = -tail; x = iw - 1 - x; }   // on the right: the same, mirrored
    uint8_t a = rounded_alpha(x - tail, y, iw - tail, h, r);
    if (a == 255 || x >= tail + r || y < h - r || x < 0 || y >= h) return a;
    int in = 0;   // the tail's corner and horn, bottom-left, as nav.c draws a reply's (4 x 4 samples)
    for (int j = 0; j < 4; j++)
        for (int i = 0; i < 4; i++)
            in += bubble_tail_inside(tail - (x + (i + 0.5f) / 4), h - (y + (j + 0.5f) / 4), (float)r, (float)tail, (float)up, 1.0f);
    int t = in * 255 / 16;
    return (uint8_t)(t > a ? t : a);
}

media_part_t media_part(int i, int iw, int h, int r, int tail)
{
    int mid = h - 2 * r, m1 = mid / 2, x = tail > 0 ? tail : 0;
    if (tail < 0) tail = -tail;
    switch (i) {
    case 0: return (media_part_t){ x, 0, iw - tail, r, true };
    case 1: return (media_part_t){ x, r, iw - tail, m1, false };
    case 2: return (media_part_t){ x, r + m1, iw - tail, mid - m1, false };
    default: return (media_part_t){ 0, h - r, iw, r, true };
    }
}
size_t media_part_bytes(media_part_t q) { return (size_t)q.w * q.h * (q.alpha ? 3 : 2); }
size_t media_pic_bytes(int iw, int h, int r, int tail)
{
    size_t n = 0;
    for (int i = 0; i < MEDIA_PARTS; i++) n += media_part_bytes(media_part(i, iw, h, r, tail));
    return n;
}
size_t media_pic_largest(int iw, int h, int r, int tail)
{
    size_t n = 0;
    for (int i = 0; i < MEDIA_PARTS; i++) { size_t b = media_part_bytes(media_part(i, iw, h, r, tail)); if (b > n) n = b; }
    return n;
}
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
static void *part_alloc(size_t n) { return heap_caps_aligned_alloc(16, n, MALLOC_CAP_SPIRAM); }
static void part_free(void *p) { heap_caps_free(p); }
#else
#include <stdlib.h>
static void *part_alloc(size_t n) { return malloc(n); }
static void part_free(void *p) { free(p); }
#endif
bool media_pic_alloc(media_pic_t *m, int iw, int h, int r, int tail)
{
    *m = (media_pic_t){ 0 };
    for (int i = 0; i < MEDIA_PARTS; i++) {   // the biggest first: if anything fails, it's that
        int k = i == 0 ? 1 : i == 1 ? 2 : i == 2 ? 3 : 0;
        if (!(m->p[k] = part_alloc(media_part_bytes(media_part(k, iw, h, r, tail))))) { media_pic_free(m); return false; }
    }
    return true;
}
void media_pic_free(media_pic_t *m)
{
    for (int i = 0; i < MEDIA_PARTS; i++) { if (m->p[i]) part_free(m->p[i]); m->p[i] = NULL; }
}
bool media_pic_ok(const media_pic_t *m)
{
    for (int i = 0; i < MEDIA_PARTS; i++) if (!m->p[i]) return false;
    return true;
}
void media_pic_put_row(media_pic_t *m, int iw, int h, int r, int tail, int y, const uint16_t *line)
{
    for (int i = 0; i < MEDIA_PARTS; i++) {
        media_part_t q = media_part(i, iw, h, r, tail);
        if (y < q.y || y >= q.y + q.h || !m->p[i]) continue;
        memcpy((uint16_t *)m->p[i] + (size_t)(y - q.y) * q.w, line + q.x, (size_t)q.w * 2);
    }
}
void media_pic_round(media_pic_t *m, int iw, int h, int r, int tail, int up)
{
    for (int i = 0; i < MEDIA_PARTS; i++) {
        media_part_t q = media_part(i, iw, h, r, tail);
        if (!q.alpha || !m->p[i]) continue;
        uint16_t *rgb = (uint16_t *)m->p[i];
        uint8_t *alpha = m->p[i] + (size_t)q.w * q.h * 2;
        for (int y = 0; y < q.h; y++)
            for (int x = 0; x < q.w; x++) {
                uint8_t a = media_bubble_alpha(q.x + x, q.y + y, iw, h, r, tail, up);
                alpha[(size_t)y * q.w + x] = a;
                if (!a) rgb[(size_t)y * q.w + x] = 0;   // outside the shape: never read
            }
    }
}
static uint32_t mix565(uint32_t a, uint32_t b, int t)   // a at t 0, b at t 32
{
    int r = ((a >> 11) * (32 - t) + (b >> 11) * t + 16) / 32, g = ((a >> 5 & 63) * (32 - t) + (b >> 5 & 63) * t + 16) / 32;
    int l = ((a & 31) * (32 - t) + (b & 31) * t + 16) / 32;
    return (uint32_t)(r << 11 | g << 5 | l);
}
void media_pic_make(media_pic_t *m, int iw, int h, int r, int tail, int up, const uint16_t *src, int s)
{
    if (iw > MEDIA_BUBBLE_IW) return;
    int w = iw, off = (h < w ? w - h : 0) / 2;   // the source scaled to iw square, its middle h rows
    const bool grow = s * 3 < w * 2;   // a thumbnail (155 px): repeated pixels would show; a still's 352 to 379 as ever
    for (int i = 0; i < MEDIA_PARTS; i++) {   // straight into the parts: no row of its own on a small task's stack
        media_part_t q = media_part(i, iw, h, r, tail);
        if (!m->p[i]) continue;
        for (int y = q.y; y < q.y + q.h; y++) {
            uint16_t *out = (uint16_t *)m->p[i] + (size_t)(y - q.y) * q.w;
            if (grow) {
                int fy = (y + off) * (s - 1) * 32 / (w - 1);
                const uint16_t *a = src + (size_t)(fy / 32) * s, *b = fy / 32 + 1 < s ? a + s : a;
                for (int x = q.x; x < q.x + q.w; x++) {
                    int fx = x * (s - 1) * 32 / (w - 1), x0 = fx / 32, x1 = x0 + 1 < s ? x0 + 1 : x0;
                    *out++ = (uint16_t)mix565(mix565(a[x0], a[x1], fx % 32), mix565(b[x0], b[x1], fx % 32), fy % 32);
                }
                continue;
            }
            int y0 = (y + off) * s / w, y1 = (y + off + 1) * s / w;
            if (y1 <= y0) y1 = y0 + 1;
            if (y1 > s) y1 = s;
            for (int x = q.x; x < q.x + q.w; x++) {
                int x0 = x * s / w, x1 = (x + 1) * s / w;
                if (x1 <= x0) x1 = x0 + 1;
                uint32_t R = 0, G = 0, B = 0, n = 0;
                for (int sy = y0; sy < y1; sy++) {
                    const uint16_t *row = src + (size_t)sy * s;
                    for (int sx = x0; sx < x1; sx++, n++) { uint16_t p = row[sx]; R += p >> 11; G += (p >> 5) & 63; B += p & 31; }
                }
                *out++ = (uint16_t)(((R + n / 2) / n) << 11 | ((G + n / 2) / n) << 5 | ((B + n / 2) / n));
            }
        }
    }
    media_pic_round(m, iw, h, r, tail, up);
}
// Nine points of each small pixel's square. From a picture already made (src NULL) its shape is read back too: its corner
// parts hold it, its middle ones are all in. Worked out again a point at a time it was 40-55 ms of the display's lock as a
// talk about a drawing began (30 Dec: "made ahead in" 94-106 ms, 50-54 before the small one)
void media_small_make(uint8_t *out, int sw, int sh, const uint16_t *src, int s, const media_pic_t *m, int iw, int h, int r, int tail, int up)
{
    uint16_t *rgb = (uint16_t *)out;
    uint8_t *alpha = out + sw * sh * 2;
    int off = (h < iw ? iw - h : 0) / 2;   // (media_pic_make's crop)
    media_part_t q[MEDIA_PARTS];
    for (int i = 0; i < MEDIA_PARTS; i++) q[i] = media_part(i, iw, h, r, tail);
    for (int y = 0; y < sh; y++) {
        int py[3], in[3];   // its three rows, and the part each is in
        for (int j = 0; j < 3; j++) {
            py[j] = (6 * y + 2 * j + 1) * h / (6 * sh);
            for (in[j] = 0; in[j] < MEDIA_PARTS - 1 && py[j] >= q[in[j]].y + q[in[j]].h; in[j]++) {}
        }
        for (int x = 0; x < sw; x++) {
            uint32_t R = 0, G = 0, B = 0, n = 0, A = 0;
            for (int i = 0; i < 3; i++) {
                int px = (6 * x + 2 * i + 1) * iw / (6 * sw);
                for (int j = 0; j < 3; j++) {
                    const media_part_t *k = &q[in[j]];
                    const uint8_t *p = m ? m->p[in[j]] : NULL;
                    bool inside = px >= k->x && px < k->x + k->w;
                    size_t at = inside ? (size_t)(py[j] - k->y) * k->w + px - k->x : 0;
                    uint8_t a = src || !p ? media_bubble_alpha(px, py[j], iw, h, r, tail, up) : !inside ? 0 : k->alpha ? p[(size_t)k->w * k->h * 2 + at] : 255;
                    A += a;
                    uint16_t c;
                    if (src) c = src[(size_t)((py[j] + off) * s / iw) * s + px * s / iw];
                    else if (a && inside && p) c = ((const uint16_t *)p)[at];
                    else continue;   // (outside its shape the parts hold nothing)
                    R += c >> 11; G += (c >> 5) & 63; B += c & 31; n++;
                }
            }
            rgb[y * sw + x] = n ? (uint16_t)((R + n / 2) / n << 11 | (G + n / 2) / n << 5 | (B + n / 2) / n) : 0;
            alpha[y * sw + x] = (uint8_t)(A / 9);
        }
    }
}
void media_soft_make(media_pic_t *m, uint8_t *small, int sw, int sh, int iw, int h, int r, int tail, int up)
{
    const int W = sw, H = sh;
    uint16_t *px = (uint16_t *)small;
    const uint8_t *alpha = small + W * H * 2;
    for (int y = 0; y < H; y++) {   // outside its shape it may hold black: the nearest one inside instead, or the edges darken
        int a = 0, b = W - 1;
        while (a < W && alpha[y * W + a] < 128) a++;
        while (b > a && alpha[y * W + b] < 128) b--;
        if (a == W) continue;
        for (int x = 0; x < a; x++) px[y * W + x] = px[y * W + a];
        for (int x = b + 1; x < W; x++) px[y * W + x] = px[y * W + b];
    }
    for (int i = 0; i < MEDIA_PARTS; i++) {
        media_part_t q = media_part(i, iw, h, r, tail);
        if (!m->p[i]) continue;
        uint16_t *out = (uint16_t *)m->p[i];
        for (int y = q.y; y < q.y + q.h; y++) {   // pixel middles to pixel middles, in 32nds
            int fy = (2 * y + 1) * H * 16 / h - 16;
            if (fy < 0) fy = 0;
            if (fy > (H - 1) * 32) fy = (H - 1) * 32;
            const uint16_t *a = px + fy / 32 * W, *b = fy / 32 + 1 < H ? a + W : a;
            for (int x = q.x; x < q.x + q.w; x++) {
                int fx = (2 * x + 1) * W * 16 / iw - 16;
                if (fx < 0) fx = 0;
                if (fx > (W - 1) * 32) fx = (W - 1) * 32;
                int x0 = fx / 32, x1 = x0 + 1 < W ? x0 + 1 : x0;
                *out++ = (uint16_t)mix565(mix565(a[x0], a[x1], fx % 32), mix565(b[x0], b[x1], fx % 32), fy % 32);
            }
        }
    }
    media_pic_round(m, iw, h, r, tail, up);
}
