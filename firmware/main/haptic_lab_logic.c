// haptic_lab_logic.c: the Haptics lab's presets and step-list maths (see haptic_lab_logic.h)
#include "haptic_lab_logic.h"
#include <stdio.h>
#include <string.h>

// (strength 0-127, ms), 0 = pause. Silent switch matches HAPTIC_SILENT_ON in haptic_logic.c.
static const hl_preset_t PRESETS[] = {
    { "Silent switch", "Like an iPhone's ring switch", true, 3, { { 127, 25 }, { 0, 70 }, { 127, 25 } } },
    { "Click", "One sharp hit", true, 1, { { 127, 10 } } },   // owner 6:37 PM: Click and Tap felt the same
    { "Tap", "A soft, round tap", true, 1, { { 76, 35 } } },
    { "Double tap", "Two quick taps", false, 3, { { 110, 20 }, { 0, 60 }, { 110, 20 } } },
    { "Success", "Rising da-DUM", false, 3, { { 70, 25 }, { 0, 60 }, { 127, 35 } } },
    { "Failure", "Three even knocks", false, 5, { { 127, 30 }, { 0, 50 }, { 127, 30 }, { 0, 50 }, { 127, 30 } } },
    { "Retry", "Try again", false, 5, { { 100, 25 }, { 0, 45 }, { 100, 25 }, { 0, 45 }, { 100, 25 } } },
    { "Start", "Two firm taps", false, 3, { { 127, 30 }, { 0, 70 }, { 127, 30 } } },
    { "Stop", "One firm push", false, 1, { { 127, 90 } } },
    { "Up", "Climbs up", false, 7, { { 40, 20 }, { 0, 30 }, { 70, 20 }, { 0, 30 }, { 100, 20 }, { 0, 30 }, { 127, 20 } } },
    { "Down", "Steps down", false, 7, { { 127, 20 }, { 0, 30 }, { 100, 20 }, { 0, 30 }, { 70, 20 }, { 0, 30 }, { 40, 20 } } },
    { "Notification", "Buzz, buzz", false, 3, { { 127, 120 }, { 0, 100 }, { 127, 120 } } },
    { "Heartbeat", "Lub-dub, twice", false, 7, { { 127, 25 }, { 0, 90 }, { 80, 25 }, { 0, 400 }, { 127, 25 }, { 0, 90 }, { 80, 25 } } },
    { "Purr", "Swells and fades", false, 30, {   // 40 -> 90 -> 40 over 600 ms (a sine), 20 ms steps
        { 43, 20 }, { 48, 20 }, { 53, 20 }, { 58, 20 }, { 63, 20 }, { 67, 20 }, { 71, 20 }, { 75, 20 }, { 79, 20 }, { 82, 20 },
        { 85, 20 }, { 87, 20 }, { 88, 20 }, { 89, 20 }, { 90, 20 }, { 90, 20 }, { 89, 20 }, { 88, 20 }, { 87, 20 }, { 85, 20 },
        { 82, 20 }, { 79, 20 }, { 75, 20 }, { 71, 20 }, { 67, 20 }, { 63, 20 }, { 58, 20 }, { 53, 20 }, { 48, 20 }, { 43, 20 } } },
    { "Long", "Half a second", false, 1, { { 127, 500 } } },
};
#define NP ((int)(sizeof(PRESETS) / sizeof(PRESETS[0])))

int hl_preset_count(void) { return NP; }
const hl_preset_t *hl_preset(int i) { return i >= 0 && i < NP ? &PRESETS[i] : NULL; }
int hl_preset_find(const char *name)
{
    for (int i = 0; name && i < NP; i++)
        if (!strcmp(name, PRESETS[i].name)) return i;
    return -1;
}

int hl_seq_ms(const hl_seq_t *q)
{
    int ms = 0;
    for (int i = 0; q && i < q->n && i < HL_MAX_STEPS; i++) ms += q->s[i].ms;
    return ms;
}

const char *hl_check(const hl_seq_t *q)
{
    if (!q || q->n == 0 || q->n > HL_MAX_STEPS) return "step count";
    if (q->s[0].level <= 0) return "starts silent";
    if (q->s[q->n - 1].level == 0) return "ends silent";
    for (int i = 0; i < q->n; i++) {
        const hl_step_t *s = &q->s[i];
        if (s->level > 127) return "level over 127";
        if (s->level < 0) {
            if (s->level < -127) return "brake over 127";
            if (q->s[i - 1].level <= 0) return "brake not after a pulse";
            if (s->ms < 1 || s->ms > HL_BRAKE_MAX_MS) return "brake length";
        } else if (s->ms < HL_MIN_STEP_MS) return "step too short to feel";
    }
    if (hl_seq_ms(q) > HL_MAX_MS) return "too long";
    return 0;
}

bool hl_add_brake(const hl_seq_t *in, hl_seq_t *out, int level, int ms)
{
    hl_seq_t o = { 0 };
    for (int i = 0; i < in->n; i++) {
        if (o.n >= HL_MAX_STEPS) return false;
        o.s[o.n++] = in->s[i];
        bool pulse_ends = in->s[i].level > 0 && (i + 1 == in->n || in->s[i + 1].level == 0);
        if (pulse_ends && ms > 0) {
            if (o.n >= HL_MAX_STEPS) return false;
            o.s[o.n++] = (hl_step_t){ (int16_t)level, (uint16_t)ms };
        }
    }
    *out = o;
    return true;
}

hl_tune_t hl_tune_default(const hl_preset_t *p) { return (hl_tune_t){ 100, 100, p && p->brake ? 1 : 0 }; }
bool hl_tune_is_default(const hl_preset_t *p, const hl_tune_t *t)
{
    hl_tune_t d = hl_tune_default(p);
    return t->strength == d.strength && t->tempo == d.tempo && !!t->brake == !!d.brake;
}
hl_tune_t hl_tune_clamp(hl_tune_t t)
{
    if (t.strength > HL_STRENGTH_MAX) t.strength = HL_STRENGTH_MAX;
    if (t.tempo < HL_TEMPO_MIN) t.tempo = HL_TEMPO_MIN;
    if (t.tempo > HL_TEMPO_MAX) t.tempo = HL_TEMPO_MAX;
    t.brake = !!t.brake;
    return t;
}

void hl_tune_apply(const hl_preset_t *p, const hl_tune_t *tin, hl_seq_t *out)
{
    hl_tune_t t = hl_tune_clamp(*tin);
    int tempo = t.tempo;
    // slower, but never past 2 s: the tempo stops where the whole still fits
    while (tempo > 1) {
        int tot = 0;
        for (int i = 0; i < p->n; i++) {
            int ms = (p->s[i].ms * tempo + 50) / 100;
            tot += ms < HL_MIN_STEP_MS ? HL_MIN_STEP_MS : ms;
        }
        if (tot <= HL_MAX_MS) break;
        tempo--;
    }
    hl_seq_t q = { .n = p->n };
    for (int i = 0; i < p->n; i++) {
        int lv = p->s[i].level;
        if (lv > 0) {
            lv = (lv * t.strength + 50) / 100;
            if (lv > 127) lv = 127;
            if (lv < 1) lv = 1;   // a pulse stays a pulse (at 0 % it can't be felt)
        }
        int ms = (p->s[i].ms * tempo + 50) / 100;
        q.s[i] = (hl_step_t){ (int16_t)lv, (uint16_t)(ms < HL_MIN_STEP_MS ? HL_MIN_STEP_MS : ms) };
    }
    if (!t.brake || !hl_add_brake(&q, out, HL_BRAKE_LEVEL, HL_BRAKE_MS)) *out = q;
}

hl_make_t hl_make_clamp(hl_make_t m)
{
    if (m.strength > 100) m.strength = 100;
    if (m.len < HL_LEN_MIN) m.len = HL_LEN_MIN;
    if (m.len > HL_LEN_MAX) m.len = HL_LEN_MAX;
    if (m.gap < HL_GAP_MIN) m.gap = HL_GAP_MIN;
    if (m.gap > HL_GAP_MAX) m.gap = HL_GAP_MAX;
    if (m.repeats < 1) m.repeats = 1;
    if (m.repeats > HL_REP_MAX) m.repeats = HL_REP_MAX;
    if (m.shape >= HL_SHAPE_N) m.shape = HL_SHAPE_NONE;
    m.brake = !!m.brake;
    return m;
}

int hl_make_build(const hl_make_t *min, hl_seq_t *out)
{
    hl_make_t m = hl_make_clamp(*min);
    int level = (m.strength * 127 + 50) / 100;
    if (level < 1) level = 1;
    int pieces = m.shape == HL_SHAPE_NONE ? 1 : m.len / HL_SHAPE_STEP_MS;
    if (pieces < 1) pieces = 1;
    int per = pieces + (m.brake ? 1 : 0) + 1;   // a pulse's steps, its brake and the gap after it
    int r = m.repeats;
    while (r > 1 && (r * m.len + (r - 1) * m.gap > HL_MAX_MS || r * per - 1 > HL_MAX_STEPS)) r--;
    hl_seq_t q = { 0 };
    for (int k = 0; k < r; k++) {
        if (k) q.s[q.n++] = (hl_step_t){ 0, m.gap };
        for (int i = 0; i < pieces; i++) {
            int ms = i + 1 < pieces ? HL_SHAPE_STEP_MS : m.len - HL_SHAPE_STEP_MS * (pieces - 1);
            int lv = level;
            if (m.shape == HL_SHAPE_FADE_IN) lv = level * (i + 1) / pieces;
            if (m.shape == HL_SHAPE_FADE_OUT) lv = level * (pieces - i) / pieces;
            q.s[q.n++] = (hl_step_t){ (int16_t)(lv < 1 ? 1 : lv), (uint16_t)ms };
        }
        if (m.brake) q.s[q.n++] = (hl_step_t){ HL_BRAKE_LEVEL, HL_BRAKE_MS };
    }
    *out = q;
    return r;
}

void hl_make_caption(const hl_make_t *min, int repeats, char *buf, size_t n)
{
    hl_make_t m = hl_make_clamp(*min);
    if (repeats <= 1) snprintf(buf, n, "1 \xC3\x97 %d ms", m.len);
    else snprintf(buf, n, "%d \xC3\x97 %d ms, %d ms apart", repeats, m.len, m.gap);
}

int hl_log_line(char *buf, size_t n, const char *when, const char *name, const hl_seq_t *q,
                int strength_pct, const char *what)
{
    int k = snprintf(buf, n, "%s\t%s\t", when ? when : "", name ? name : "");
    for (int i = 0; q && i < q->n && k >= 0 && (size_t)k < n; i++)
        k += snprintf(buf + k, n - k, "%s%d/%d", i ? " " : "", q->s[i].level, q->s[i].ms);
    if (k >= 0 && (size_t)k < n) k += snprintf(buf + k, n - k, "\t%d%%\t%s\n", strength_pct, what ? what : "");
    return k;
}

const hl_dot_style_t HL_DOTS_CARD = { 14, 8, 90, 0.3f };
const hl_dot_style_t HL_DOTS_BIG = { 22, 12, 220, 0.5f };

int hl_dots(const hl_seq_t *q, const hl_dot_style_t *st, hl_dot_t *out, int max, int *width)
{
    int n = 0, x = 0, i = 0, gap = 0;
    while (i < q->n) {
        if (q->s[i].level == 0) {   // a pause: one gap before the next pulse, wider for a long one
            int ms = 0;
            while (i < q->n && q->s[i].level == 0) ms += q->s[i++].ms;
            gap = ms >= HL_DOT_LONG_GAP_MS ? 3 * st->gap : st->gap;
            continue;
        }
        if (n) x += gap;
        gap = 0;
        int ms = 0, top = 0;
        while (i < q->n && q->s[i].level != 0) {
            ms += q->s[i].ms;
            if (q->s[i].level > top) top = q->s[i].level;
            i++;
        }
        int w = st->d;
        if (ms > HL_DOT_SHORT_MS) {
            w = st->d + (int)((ms - HL_DOT_SHORT_MS) * st->px_ms + 0.5f);
            if (w > st->cap) w = st->cap;
        }
        if (n < max) {
            out[n].x = (int16_t)x;
            out[n].w = (int16_t)w;
            out[n].opa = (uint8_t)(255.0f * (0.35f + 0.65f * (top > 127 ? 127 : top) / 127.0f) + 0.5f);
            n++;
        }
        x += w;
    }
    if (width) *width = x;
    return n;
}
