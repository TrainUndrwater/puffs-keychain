// The Watch home screen's rules (home_watch_logic.h); no LVGL, so the host tests compile it.
#include "home_watch_logic.h"
#include <stdio.h>

// a is newer than b: the Mac's exact time when both have it, else the smaller age
static bool newer(const int64_t *at, const int *age, int a, int b)
{
    int64_t ta = at ? at[a] : 0, tb = at ? at[b] : 0;
    if (ta && tb && ta != tb) return ta > tb;
    int ga = age ? age[a] : 0, gb = age ? age[b] : 0;
    return ga < gb;
}

int hw_stack_order(const int64_t *alert_at, const int *alert_age_min, int n_alerts,
                   bool upnext, bool weather, bool music, hw_ref_t *out, int max)
{
    int k = 0, idx[64];
    if (n_alerts < 0) n_alerts = 0;
    if (n_alerts > 64) n_alerts = 64;
    for (int i = 0; i < n_alerts; i++) idx[i] = i;
    // insertion sort, newest first; equal ones keep the Mac's order
    for (int i = 1; i < n_alerts; i++) {
        int v = idx[i], j = i - 1;
        while (j >= 0 && newer(alert_at, alert_age_min, v, idx[j])) { idx[j + 1] = idx[j]; j--; }
        idx[j + 1] = v;
    }
    for (int i = 0; i < n_alerts && i < HW_MAX_ALERTS && k < max; i++) out[k++] = (hw_ref_t){ HW_CARD_ALERT, (int8_t)idx[i] };
    if (upnext && k < max) out[k++] = (hw_ref_t){ HW_CARD_UPNEXT, -1 };
    if (weather && k < max) out[k++] = (hw_ref_t){ HW_CARD_WEATHER, -1 };
    if (music && k < max) out[k++] = (hw_ref_t){ HW_CARD_MUSIC, -1 };
    return k;
}

void hw_clock_text(int hour24, int min, char *buf, size_t n)
{
    int h = ((hour24 % 24) + 24) % 24 % 12;
    snprintf(buf, n, "%d:%02d", h ? h : 12, ((min % 60) + 60) % 60);
}

void hw_date_text(int wday, int mon, int mday, char *buf, size_t n)
{
    static const char *days[] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
    static const char *mons[] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };
    snprintf(buf, n, "%s\n%s\n%d", days[((wday % 7) + 7) % 7], mons[((mon % 12) + 12) % 12], mday);
}

int hw_flip(int dy, float v_px_ms, int idx, int n)
{
    int dir = dy < 0 ? 1 : -1;   // up: the next card comes forward
    int ady = dy < 0 ? -dy : dy;
    bool flick = ady >= 8 && ((dy < 0 && v_px_ms < -0.5f) || (dy > 0 && v_px_ms > 0.5f));
    if (ady <= HW_FLIP_PX && !flick) return 0;
    int to = idx + dir;
    return to >= 0 && to < n ? dir : 0;
}

float hw_drag_t(int dy, int idx, int n)
{
    int dir = dy < 0 ? 1 : -1;
    float t = (float)(dy < 0 ? -dy : dy) / HW_CARD_PX;
    if (t > 1) t = 1;
    int to = idx + dir;
    if (to < 0 || to >= n) { t *= 0.25f; if (t > 0.1f) t = 0.1f; }   // the end of the stack: a little give
    return t;
}
