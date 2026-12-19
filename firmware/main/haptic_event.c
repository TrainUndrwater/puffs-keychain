// haptic_event.c: see haptic_event.h
#include "haptic_event.h"
#include <string.h>

int hx_level(int i)
{
    if (i <= 0) return 0;
    if (i >= 100) return 127;
    int l = (i * 127 + 50) / 100;
    return l < 1 ? 1 : l;
}
int hx_hz(int s, int res_hz)
{
    s = s < 0 ? 0 : s > 100 ? 100 : s;
    int pct = HX_SHARP_LO_PCT + (HX_SHARP_HI_PCT - HX_SHARP_LO_PCT) * s / 100;   // x10
    return (res_hz * pct + 500) / 1000;
}
int hx_brake_level(int s)
{
    s = s < 0 ? 0 : s > 100 ? 100 : s;
    return -(60 + 67 * s / 100);
}
int hx_cycle_us(int hz) { return hz > 0 ? (1000000 + hz / 2) / hz : 0; }

#define HX_TRANSIENT_MS 10   // a transient holds the timeline this long (one cycle + half a brake, with room)

static int ev_end(const hx_event_t *e) { return e->at_ms + (e->kind == HX_TRANSIENT ? HX_TRANSIENT_MS : e->dur_ms); }

static const char *curve_check(const hx_point_t *c, int n, int dur)
{
    if (!c) return n ? "curve count without points" : NULL;
    if (n < 2) return "a curve needs 2 points";
    for (int k = 0; k < n; k++) {
        if (c[k].v > 100) return "curve value over 100";
        if (c[k].t_ms > dur) return "curve point after the event ends";
        if (k && c[k].t_ms <= c[k - 1].t_ms) return "curve points out of order";
    }
    return NULL;
}

const char *hx_check(const hx_pattern_t *p)
{
    if (!p || !p->ev || p->n < 1) return "empty";
    if (p->sound > HX_SOUND_SOFT) return "unknown sound";
    for (int k = 0; k < p->n; k++) {
        const hx_event_t *e = &p->ev[k];
        if (e->kind > HX_CONTINUOUS) return "unknown kind";
        if (e->i > 100 || e->s > 100) return "intensity or sharpness over 100";
        if (e->i == 0) return "an event with no intensity";
        if (e->kind == HX_CONTINUOUS) {
            if (e->dur_ms < HX_CHUNK_MS) return "a buzz shorter than 10 ms";
            if (e->attack_ms + e->decay_ms > e->dur_ms) return "attack and decay longer than the buzz";
            const char *w = curve_check(e->icurve, e->icurve_n, e->dur_ms);
            if (!w) w = curve_check(e->scurve, e->scurve_n, e->dur_ms);
            if (w) return w;
        } else if (e->dur_ms || e->icurve || e->scurve) return "a transient has no length or curves";
        if (k && e->at_ms < ev_end(&p->ev[k - 1])) return "events overlap or are out of order";
        if (ev_end(e) > HX_MAX_MS) return "too long";
    }
    return NULL;
}

static int curve_at(const hx_point_t *c, int n, int t, int dflt)
{
    if (!c || n < 2) return dflt;
    if (t <= c[0].t_ms) return c[0].v;
    for (int k = 1; k < n; k++)
        if (t <= c[k].t_ms) return c[k - 1].v + (c[k].v - c[k - 1].v) * (t - c[k - 1].t_ms) / (c[k].t_ms - c[k - 1].t_ms);
    return c[n - 1].v;
}

static bool put(hx_seg_t *out, int max, int *n, hx_seg_t s)
{
    if (s.us == 0) return true;
    if (*n >= max) return false;
    out[(*n)++] = s;
    return true;
}
static bool brake(hx_seg_t *out, int max, int *n, int s, int res_hz, int *cursor_us)
{
    if (s < HX_BRAKE_MIN_S) return true;   // soft: no brake, it rings a little
    int us = hx_cycle_us(res_hz) / 2;
    *cursor_us += us;
    return put(out, max, n, (hx_seg_t){ (int16_t)hx_brake_level(s), (uint16_t)us, (uint16_t)res_hz, HX_SEG_BRAKE });
}

int hx_render(const hx_pattern_t *p, int res_hz, hx_seg_t *out, int max)
{
    if (hx_check(p) || res_hz < 100 || res_hz > 300 || !out) return -1;
    int n = 0, cur = 0;   // cur: where the timeline is, in us
    for (int k = 0; k < p->n; k++) {
        const hx_event_t *e = &p->ev[k];
        int at = e->at_ms * 1000;
        if (at > cur) {   // a pause up to the event
            int gap = at - cur;
            while (gap > 0) {   // us is 16-bit: pauses in pieces of at most 60 ms
                int g = gap > 60000 ? 60000 : gap;
                if (!put(out, max, &n, (hx_seg_t){ 0, (uint16_t)g, (uint16_t)res_hz, 0 })) return -1;
                gap -= g;
            }
            cur = at;
        }
        if (e->kind == HX_TRANSIENT) {
            int hz = hx_hz(e->s, res_hz), us = hx_cycle_us(hz);
            int d = e->s - 50;
            uint8_t f = (d < 0 ? -d : d) <= HX_KICK_WINDOW ? HX_SEG_KICK : 0;
            if (!put(out, max, &n, (hx_seg_t){ (int16_t)hx_level(e->i), (uint16_t)us, (uint16_t)hz, f })) return -1;
            cur += us;
            if (!brake(out, max, &n, e->s, res_hz, &cur)) return -1;
        } else {
            int s_end = e->s;
            for (int t = 0; t < e->dur_ms; t += HX_CHUNK_MS) {
                int len = e->dur_ms - t < HX_CHUNK_MS ? e->dur_ms - t : HX_CHUNK_MS;
                int mid = t + len / 2;
                int env = 100;
                if (e->attack_ms && mid < e->attack_ms) env = env * mid / e->attack_ms;
                if (e->decay_ms && e->dur_ms - mid < e->decay_ms) env = env * (e->dur_ms - mid) / e->decay_ms;
                int i = e->i * curve_at(e->icurve, e->icurve_n, mid, 100) / 100 * env / 100;
                int s = curve_at(e->scurve, e->scurve_n, mid, e->s);
                s_end = s;
                int lv = i > 0 ? hx_level(i) : 0;
                if (!put(out, max, &n, (hx_seg_t){ (int16_t)lv, (uint16_t)(len * 1000), (uint16_t)hx_hz(s, res_hz), 0 })) return -1;
                cur += len * 1000;
            }
            if (!brake(out, max, &n, s_end, res_hz, &cur)) return -1;
        }
    }
    return n;
}

int hx_render_us(const hx_seg_t *s, int n)
{
    int t = 0;
    for (int k = 0; k < n; k++) t += s[k].us;
    return t;
}

// ---- the named set. Starting points from Apple's UIFeedbackGenerator feel (selection: the lightest,
// sharpest tick; light / medium / heavy impacts; soft rings, rigid is hard and short; success rises in two,
// warning falls in two, error is three quick knocks) and TI DRV2605's library (strong click, sharp tick,
// double click ~100 ms apart). Ours keep today's Silent on (two strong taps ~95 ms apart), Purr's
// faint-full-faint swell and Music up's climbing pulses.
#define T(i_, s_, at_) { HX_TRANSIENT, (i_), (s_), (at_), 0, 0, 0, NULL, 0, NULL, 0 }
static const hx_event_t E_SELECTION[] = { T(40, 90, 0) };
static const hx_event_t E_LIGHT[]     = { T(50, 65, 0) };
static const hx_event_t E_MEDIUM[]    = { T(75, 55, 0) };
static const hx_event_t E_HEAVY[]     = { T(100, 45, 0) };
static const hx_event_t E_SOFT[]      = { T(65, 10, 0) };
static const hx_event_t E_RIGID[]     = { T(90, 100, 0) };
static const hx_event_t E_SUCCESS[]   = { T(60, 60, 0), T(100, 75, 100) };
static const hx_event_t E_WARNING[]   = { T(100, 60, 0), T(60, 60, 120) };
static const hx_event_t E_ERROR[]     = { T(85, 70, 0), T(85, 70, 80), T(100, 55, 160) };
static const hx_event_t E_SILENT_ON[] = { T(100, 80, 0), T(100, 80, 95) };
static const hx_event_t E_SILENT_OFF[] = { T(60, 80, 0) };
static const hx_point_t PURR_I[] = { { 0, 34 }, { 300, 100 }, { 600, 34 } };
static const hx_event_t E_PURR[] = { { HX_CONTINUOUS, 100, 30, 0, 600, 0, 0, PURR_I, 3, NULL, 0 } };
static const hx_event_t E_MUSIC_UP[] = {
    T(43, 40, 0), T(59, 50, 45), T(75, 60, 95), T(91, 70, 150),
    { HX_CONTINUOUS, 100, 75, 210, 45, 0, 10, NULL, 0, NULL, 0 } };
static const hx_event_t E_MUSIC_DOWN[] = {
    { HX_CONTINUOUS, 100, 75, 0, 45, 0, 10, NULL, 0, NULL, 0 },
    T(91, 70, 100), T(75, 60, 155), T(59, 50, 205), T(43, 40, 250) };
// Thinking (owner, 17 Dec 5:51 PM: back, in chat and on home): a faint, soft broken heartbeat
static const hx_event_t E_THINKING[] = { T(30, 15, 0), T(22, 15, 150) };
// Text (5:51 PM: "tap any time a blob of text is displayed"): Selection, lighter
static const hx_event_t E_TEXT[]     = { T(25, 90, 0) };
#undef T

#define P(name_, snd_, ev_) { name_, snd_, sizeof(ev_) / sizeof(ev_[0]), ev_ }
static const hx_pattern_t NAMED[] = {
    P("selection", HX_SOUND_CLACK, E_SELECTION),
    P("light", HX_SOUND_CLACK, E_LIGHT),
    P("medium", HX_SOUND_CLACK, E_MEDIUM),
    P("heavy", HX_SOUND_CLACK, E_HEAVY),
    P("soft", HX_SOUND_SOFT, E_SOFT),
    P("rigid", HX_SOUND_CLACK, E_RIGID),
    P("success", HX_SOUND_NONE, E_SUCCESS),
    P("warning", HX_SOUND_NONE, E_WARNING),
    P("error", HX_SOUND_NONE, E_ERROR),
    P("silent.on", HX_SOUND_NONE, E_SILENT_ON),
    P("silent.off", HX_SOUND_NONE, E_SILENT_OFF),
    P("purr", HX_SOUND_NONE, E_PURR),
    P("music.up", HX_SOUND_NONE, E_MUSIC_UP),
    P("music.down", HX_SOUND_NONE, E_MUSIC_DOWN),
    P("thinking", HX_SOUND_NONE, E_THINKING),
    P("text", HX_SOUND_NONE, E_TEXT),
};
#undef P

int hx_named_count(void) { return (int)(sizeof(NAMED) / sizeof(NAMED[0])); }
const hx_pattern_t *hx_named(int i) { return i >= 0 && i < hx_named_count() ? &NAMED[i] : NULL; }
const hx_pattern_t *hx_named_find(const char *name)
{
    for (int i = 0; name && i < hx_named_count(); i++)
        if (!strcmp(NAMED[i].name, name)) return &NAMED[i];
    return NULL;
}

int hx_named_index(const char *name)
{
    const hx_pattern_t *p = hx_named_find(name);
    return p ? (int)(p - NAMED) : -1;
}

int hx_apply(const hx_pattern_t *p, const hx_edit_t *ed, hx_event_t *out)
{
    if (!p || !out) return 0;
    int n = p->n > HX_EV_MAX ? HX_EV_MAX : p->n;
    for (int k = 0; k < n; k++) {
        out[k] = p->ev[k];
        if (ed && ed[k].i <= 100 && ed[k].i > 0) out[k].i = ed[k].i;
        if (ed && ed[k].s <= 100) out[k].s = ed[k].s;
    }
    return n;
}

bool hx_pad_should_play(int travel_px, int since_ms) { return travel_px >= HX_PAD_STEP_PX && since_ms >= HX_PAD_GAP_MS; }
