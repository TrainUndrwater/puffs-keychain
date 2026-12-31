#include "gallery_logic.h"
#include "cam_alert_logic.h"   // camplay_fits
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

bool gallery_rows_seen(int scroll_y, int view_h, int n, int *r0, int *r1)
{
    if (n <= 0) return false;
    int top = scroll_y - GALLERY_TOP, bot = scroll_y + view_h - GALLERY_TOP, rows = gallery_rows(n);
    *r0 = top < 0 ? 0 : top / GALLERY_TILE;
    *r1 = bot < 0 ? 0 : (bot - 1) / GALLERY_TILE;
    if (*r1 > rows - 1) *r1 = rows - 1;
    if (*r0 > *r1) *r0 = *r1;
    return true;
}

bool gallery_window(int scroll_y, int view_h, int n, int ahead, int *first, int *last)
{
    int r0, r1, rows = gallery_rows(n);
    if (!gallery_rows_seen(scroll_y, view_h, n, &r0, &r1)) return false;
    r0 = r0 - ahead < 0 ? 0 : r0 - ahead;
    r1 = r1 + ahead > rows - 1 ? rows - 1 : r1 + ahead;
    if (ahead > 1) {
        while (r1 - r0 + 1 < GALLERY_HOLD_ROWS && r1 < rows - 1) r1++;
        while (r1 - r0 + 1 < GALLERY_HOLD_ROWS && r0 > 0) r0--;
    }
    *first = r0 * GALLERY_COLS;
    *last = r1 * GALLERY_COLS + GALLERY_COLS - 1;
    if (*last > n - 1) *last = n - 1;
    return true;
}

void gallery_when(time_t at, time_t now, char *out, size_t n)
{
    struct tm a, b;
    localtime_r(&at, &a);
    localtime_r(&now, &b);
    int h = a.tm_hour % 12 ? a.tm_hour % 12 : 12;
    const char *ap = a.tm_hour < 12 ? "AM" : "PM";
    time_t y = now - 86400;
    struct tm c;
    localtime_r(&y, &c);
    static const char *mon[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday) snprintf(out, n, "Today %d:%02d %s", h, a.tm_min, ap);
    else if (a.tm_year == c.tm_year && a.tm_yday == c.tm_yday) snprintf(out, n, "Yesterday %d:%02d %s", h, a.tm_min, ap);
    else snprintf(out, n, "%s %d, %d:%02d %s", mon[a.tm_mon % 12], a.tm_mday, h, a.tm_min, ap);
}

long gallery_id_of(const char *name, const char *ext)
{
    if (!name || !ext) return -1;
    size_t ln = strlen(name), le = strlen(ext);
    if (ln != 8 + le || strcmp(name + 8, ext) != 0) return -1;
    long v = 0;
    for (int i = 0; i < 8; i++) {
        if (name[i] < '0' || name[i] > '9') return -1;
        v = v * 10 + (name[i] - '0');
    }
    if (gallery_sample_id((uint32_t)v)) return -1;   // the practice's: one left by a restart is never listed
    return v;
}

void gallery_dots(int n, int cur, int *first, int *count)
{
    if (n <= 0) { *first = *count = 0; return; }
    int k = n < GALLERY_DOTS ? n : GALLERY_DOTS;
    int f = cur - k / 2;
    if (f < 0) f = 0;
    if (f > n - k) f = n - k;
    *first = f;
    *count = k;
}

int gallery_full_side(size_t free_now, size_t largest)
{
    return camplay_fits(free_now, largest, GALLERY_GLASS, 1) ? GALLERY_GLASS : GALLERY_FULL;
}

gallery_call_t gallery_call_pic(bool in_frame_block, int frame_blocks_free, size_t free_now)
{
    if (in_frame_block) return GC_KEEP;
    if (frame_blocks_free > 0) return GC_MOVE;
    return free_now >= GALLERY_CALL_FREE ? GC_KEEP : GC_SMALL;
}

static uint32_t mix565(uint16_t a, uint16_t b, int t, int of)   // a at t 0, b at t of
{
    int r = ((a >> 11) * (of - t) + (b >> 11) * t + of / 2) / of, g = ((a >> 5 & 63) * (of - t) + (b >> 5 & 63) * t + of / 2) / of;
    int l = ((a & 31) * (of - t) + (b & 31) * t + of / 2) / of;
    return (uint32_t)(r << 11 | g << 5 | l);
}
void gallery_mine_make(uint16_t *out, int d, int r, uint16_t edge, const uint16_t *thm, int s)
{
    for (int y = 0; y < d; y++) {
        int fy = d > 1 ? y * (s - 1) * 32 / (d - 1) : 0, y0 = fy / 32, y1 = y0 + 1 < s ? y0 + 1 : y0;
        for (int x = 0; x < d; x++) {
            int fx = d > 1 ? x * (s - 1) * 32 / (d - 1) : 0, x0 = fx / 32, x1 = x0 + 1 < s ? x0 + 1 : x0;
            uint16_t top = (uint16_t)mix565(thm[y0 * s + x0], thm[y0 * s + x1], fx % 32, 32);
            uint16_t bot = (uint16_t)mix565(thm[y1 * s + x0], thm[y1 * s + x1], fx % 32, 32);
            uint16_t px = (uint16_t)mix565(top, bot, fy % 32, 32);
            // the corners: how much of the pixel is inside, 4 x 4 looks
            int cx = x < r ? r : x >= d - r ? d - r : -1, cy = y < r ? r : y >= d - r ? d - r : -1;
            if (cx >= 0 && cy >= 0) {
                int in = 0;
                for (int k = 0; k < 16; k++) {
                    int ux = (x - cx) * 8 + (k % 4) * 2 + 1, uy = (y - cy) * 8 + (k / 4) * 2 + 1;
                    in += ux * ux + uy * uy <= r * r * 64;
                }
                px = (uint16_t)mix565(edge, px, in, 16);
            }
            out[y * d + x] = px;
        }
    }
}

int gallery_zoom_in(int r, int y)
{
    int x = 0;
    while (x < r && (2 * (r - x) - 1) * (2 * (r - x) - 1) + (2 * (r - y) - 1) * (2 * (r - y) - 1) > 4 * r * r) x++;
    return x;
}
void gallery_zoom(uint16_t *dst, int stride, int bx, int by, int cx1, int cy1, int cx2, int cy2, const uint16_t *src, int side, int x, int y, int size, int r)
{
    if (size <= 0 || side <= 0) return;
    if (r > size / 2) r = size / 2;
    const uint32_t st = ((uint32_t)side << 16) / (uint32_t)size;
    int in = 0, in_of = -1;
    for (int v = cy1 > y ? cy1 : y; v <= cy2 && v < y + size; v++) {
        const int e = v - y < size - 1 - (v - y) ? v - y : size - 1 - (v - y);
        if (e >= r) in = 0;
        else if (e != in_of) { in = gallery_zoom_in(r, e); in_of = e; }
        int a = x + in, b = x + size - 1 - in;
        if (a < cx1) a = cx1;
        if (b > cx2) b = cx2;
        const uint16_t *s = src + (size_t)((uint32_t)(v - y) * st >> 16) * side;
        uint16_t *p = dst + (size_t)(v - by) * stride + (a - bx);
        uint32_t f = (uint32_t)(a - x) * st;
        int n = b - a + 1;
        if (size == side) { if (n > 0) memcpy(p, s + (a - x), (size_t)n * 2); continue; }
        for (; n >= 4; n -= 4, p += 4) { p[0] = s[f >> 16]; f += st; p[1] = s[f >> 16]; f += st; p[2] = s[f >> 16]; f += st; p[3] = s[f >> 16]; f += st; }
        for (; n > 0; n--, f += st) *p++ = s[f >> 16];
    }
}
void gallery_card_make(uint16_t *out, const uint16_t *src, int side)
{
    const int d = GALLERY_CARD;
    if (side == 2 * d) {
#define AVG(a, b) (((a) & (b)) + ((((a) ^ (b)) & 0xF7DE) >> 1))
        for (int y = 0; y < d; y++) {
            const uint16_t *a = src + (size_t)2 * y * side, *b = a + side;
            for (int x = 0; x < d; x++, a += 2, b += 2) { uint32_t t = AVG(a[0], a[1]), u = AVG(b[0], b[1]); *out++ = (uint16_t)AVG(t, u); }
        }
        return;
    }
#define SPREAD(c) (((c) | (uint32_t)(c) << 16) & 0x07E0F81F)
    const uint32_t step = (uint32_t)(((side - 1) << 16) / (d - 1));
    for (int y = 0; y < d; y++) {
        const uint32_t fy = (uint32_t)y * step, ty = fy >> 11 & 31;
        const uint16_t *a = src + (size_t)(fy >> 16) * side, *b = (int)(fy >> 16) + 1 < side ? a + side : a;
        for (int x = 0; x < d; x++) {
            const uint32_t fx = (uint32_t)x * step, i = fx >> 16, j = (int)i + 1 < side ? i + 1 : i, tx = fx >> 11 & 31;
            uint32_t t = SPREAD(a[i]), u = SPREAD(b[i]);
            t = (t * (32 - tx) + SPREAD(a[j]) * tx) >> 5 & 0x07E0F81F;
            u = (u * (32 - tx) + SPREAD(b[j]) * tx) >> 5 & 0x07E0F81F;
            t = (t * (32 - ty) + u * ty) >> 5 & 0x07E0F81F;
            *out++ = (uint16_t)(t | t >> 16);
        }
    }
}
int gallery_place(const uint32_t *ids, int n, uint32_t id)
{
    int i = 0;
    while (i < n && ids[i] > id) i++;
    return i;
}
long gallery_left_of(const char *name)
{
    long v = gallery_id_of(name, ".thm");
    if (v < 0) v = gallery_id_of(name, ".json");
    if (v < 0 && name && name[0] == 'a') v = gallery_id_of(name + 1, "");
    return v > 0 ? v : -1;
}
uint32_t gallery_top_read(const char *text)
{
    uint32_t v = 0;
    int n = 0;
    for (; text && n < 8 && text[n] >= '0' && text[n] <= '9'; n++) v = v * 10 + (uint32_t)(text[n] - '0');
    return n == 8 && !gallery_sample_id(v) ? v : 0;     // written whole: eight digits
}
