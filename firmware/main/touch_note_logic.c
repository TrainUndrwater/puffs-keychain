#include "touch_note_logic.h"
#include <stdio.h>
#include <stdlib.h>

bool tn_report(const uint8_t *d, size_t n, uint8_t *size, uint8_t *points)
{
    if (!d || n != TN_BYTES || d[6] != 0xAB) return false;
    *points = d[5] & 0x7F;
    *size = *points ? d[4] : 0;
    return true;
}

void tn_read(tn_t *t, bool down, int x, int y, uint8_t size, uint8_t points, bool made_up, int64_t now)
{
    if (!down) { if (t->down) { t->down = false; t->up = now; } return; }
    if (!t->down) {
        t->since_up = t->up ? now - t->up : -1;
        t->since_woke = t->woke ? now - t->woke : -1;
        t->down = true; t->made_up = made_up; t->what = TN_NONE;
        t->points = 0; t->mg = -1;
        t->x0 = (int16_t)x; t->y0 = (int16_t)y; t->off = 0; t->off150 = t->off300 = -1;
        t->t0 = now;
    }
    (void)size;
    if (points > t->points) t->points = points;
    int dx = abs(x - t->x0), dy = abs(y - t->y0);
    t->off = (int16_t)(dx > dy ? dx : dy);
    if (t->off150 < 0 && now - t->t0 >= 150000) t->off150 = t->off;
    if (t->off300 < 0 && now - t->t0 >= 300000) t->off300 = t->off;
}

void tn_home(tn_t *t, int what) { if (t->down && what > t->what) t->what = (uint8_t)what; }

bool tn_look(const tn_t *t, int64_t now) { return t->down && t->what && !t->made_up && now - t->t0 < TN_LOOK_MS * 1000; }
void tn_moved(tn_t *t, const int16_t mg[3])
{
    if (t->mg < 0) { for (int i = 0; i < 3; i++) t->mg0[i] = mg[i]; t->mg = 0; }
    for (int i = 0; i < 3; i++) { int d = abs(mg[i] - t->mg0[i]); if (d > t->mg) t->mg = (int16_t)(d > 32000 ? 32000 : d); }
}

static int secs(int64_t us) { return us < 0 ? -1 : us > 999000000 ? 999 : (int)(us / 100000); }   // tenths
int tn_line(tn_t *t, int64_t now, char *out, size_t n)
{
    static const char *const WHAT[] = { "", "tap", "drag", "almost a hold", "hold", "hold refused at the edge", "hold refused as the case moved" };
    int what = t->what, ms = (int)((t->up - t->t0) / 1000);
    t->what = TN_NONE;
    if (t->down || !what || t->made_up || (what < TN_ALMOST && ms <= TN_LONG_MS)) return 0;
    if (!t->hour || now - t->hour >= 3600LL * 1000000) { t->hour = now; t->lines = t->rest = 0; }
    if (t->lines >= TN_HOUR || (what < TN_ALMOST && t->rest >= TN_HOUR_REST)) return 0;
    t->lines++;
    if (what < TN_ALMOST) t->rest++;
    int a = secs(t->since_up), b = secs(t->since_woke);
    return snprintf(out, n, "home touch: %s, %d ms, case %d mg, at %d,%d, moved %d/%d/%d px, points %u, "
                    "%d.%d s after a touch, %d.%d s awake"   /* moved: by 150 ms, by 300, at the end */, WHAT[what], ms, t->mg, t->x0, t->y0,
                    t->off150, t->off300, t->off, t->points, a < 0 ? 0 : a / 10, a < 0 ? 0 : a % 10, b < 0 ? 0 : b / 10, b < 0 ? 0 : b % 10);
}
