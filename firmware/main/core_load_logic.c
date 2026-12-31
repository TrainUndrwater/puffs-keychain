#include "core_load.h"
#include <stdio.h>
#include <string.h>

// lvgl (layout, touch, the waveform's pills), swdraw (painting), capture (the mics and the echo canceller), livemic
// (Opus out), livertc (the connection, Opus in), livespk, tiT (TCP/IP), wifi, sprites (the face)
const char *const CORE_LOAD_SAID[CORE_LOAD_N] = { "screen", "drawing", "mic", "opus", "rtc", "speaker", "net", "wifi", "face" };

bool core_load_due(const char *name, bool talk) { return name && (talk || !strcmp(name, "messages scroll")); }

int core_load_line(char *out, size_t n, const char *name, int ms, const core_load_t *a, const core_load_t *b)
{
    if (ms < 60 || !n) return 0;
    float pct = 0.1f / ms;   // us over ms: % of a core
    float rest = 200 - (b->idle[0] - a->idle[0]) * pct - (b->idle[1] - a->idle[1]) * pct;
    int at = snprintf(out, n, "cores: %s %d ms; free %.0f/%.0f%%", name, ms, (b->idle[0] - a->idle[0]) * pct, (b->idle[1] - a->idle[1]) * pct);
    for (int i = 0; i < CORE_LOAD_N; i++) {
        float p = (b->us[i] - a->us[i]) * pct;
        if (!a->us[i] || !b->us[i]) p = 0;   // made or gone in between: not known (its time is in "rest")
        rest -= p;
        if (p >= 1 && at < (int)n) at += snprintf(out + at, n - at, ", %s %.0f", CORE_LOAD_SAID[i], p);
    }
    if (at < (int)n) at += snprintf(out + at, n - at, ", rest %.0f", rest > 0 ? rest : 0);
    return at < (int)n ? at : (int)n - 1;
}
