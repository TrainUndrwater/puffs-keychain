#include "gallery_logic.h"
#include "cam_alert_logic.h"   // camplay_fits
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

bool gallery_window(int scroll_y, int view_h, int n, int *first, int *last)
{
    if (n <= 0) return false;
    int top = scroll_y - GALLERY_TOP, bot = scroll_y + view_h - GALLERY_TOP;
    int r0 = top < 0 ? 0 : top / GALLERY_TILE, r1 = bot < 0 ? 0 : (bot - 1) / GALLERY_TILE;
    r0 -= 1;
    r1 += 1;
    int rows = gallery_rows(n);
    if (r0 < 0) r0 = 0;
    if (r1 > rows - 1) r1 = rows - 1;
    if (r0 > r1) r0 = r1;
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
