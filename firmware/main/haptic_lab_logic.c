// haptic_lab_logic.c: the Haptics lab's presets and step-list maths (see haptic_lab_logic.h)
#include "haptic_lab_logic.h"
#include <stdio.h>
#include <string.h>

// (strength 0-127, ms), 0 = pause. Silent switch matches HAPTIC_SILENT_ON in haptic_logic.c.
static const hl_preset_t PRESETS[] = {
    { "Silent on", "Like an iPhone's ring switch", true, 3, { { 127, 25 }, { 0, 70 }, { 127, 25 } } },   // two again (owner, 16 Dec 10:17 PM)
    // owner 7:25 PM: Click shorter still, about one cycle at resonance (HL_CLICK_MS, the one step
    // allowed under HL_MIN_STEP_MS); Tap, Double tap, Failure and Retry gone; Start is click click;
    // Up and Down ramp from soft to a clearly stronger end; Notification is now Error
    { HL_CLICK, "A light tap", true, 1, { { HL_CLICK_LV, HL_CLICK_MS } } },
    { "Success", "Rising da-DUM", false, 3, { { 70, 25 }, { 0, 60 }, { 127, 35 } } },
    { "Start", "Click, click", true, 3, { { 127, HL_CLICK_MS }, { 0, 70 }, { 127, HL_CLICK_MS } } },
    { "Stop", "One firm push", false, 1, { { 127, 90 } } },
    // Music up / down and Music up, fast are gone (owner, 17 Dec 1:04 PM): a volume clicks once per 1 % like any slider
    { "Error", "Something went wrong", false, 3, { { 127, 120 }, { 0, 100 }, { 127, 120 } } },
    { "Heartbeat", "Lub-dub, twice", false, 7, { { 127, 25 }, { 0, 90 }, { 80, 25 }, { 0, 400 }, { 127, 25 }, { 0, 90 }, { 80, 25 } } },
    { "Purr on", "Faint, swelling to full", false, 30, {   // fade to swell, 43 -> 127 over 600 ms (owner, 16 Dec 10:17 PM)
        { 43, 20 }, { 44, 20 }, { 45, 20 }, { 47, 20 }, { 49, 20 }, { 51, 20 }, { 54, 20 }, { 57, 20 }, { 60, 20 }, { 64, 20 },
        { 68, 20 }, { 72, 20 }, { 76, 20 }, { 81, 20 }, { 85, 20 }, { 89, 20 }, { 94, 20 }, { 98, 20 }, { 102, 20 }, { 106, 20 },
        { 110, 20 }, { 113, 20 }, { 116, 20 }, { 119, 20 }, { 121, 20 }, { 123, 20 }, { 125, 20 }, { 126, 20 }, { 127, 20 }, { 127, 20 } } },
    { "Long", "Half a second", false, 1, { { 127, 500 } } },
    // owner, 16 Dec 7:40 PM: an experimental Silent response, three short deliberate buzzes. Last in the
    // list, so the saved tunes (one per preset, in order) stay with their presets.
    { "Silent, three", "Three short, clean buzzes", true, 5,
      { { 127, 12 }, { 0, 45 }, { 127, 12 }, { 0, 45 }, { 127, 12 } } },   // 7:46 PM: more staccato
    // Purr on's inverse (owner, 16 Dec 10:17 PM): swell to fade, 127 -> 43; listed right below Purr on
    { "Purr off", "Full, fading to faint", false, 30, {
        { 127, 20 }, { 127, 20 }, { 126, 20 }, { 125, 20 }, { 123, 20 }, { 121, 20 }, { 119, 20 }, { 116, 20 }, { 113, 20 }, { 110, 20 },
        { 106, 20 }, { 102, 20 }, { 98, 20 }, { 94, 20 }, { 89, 20 }, { 85, 20 }, { 81, 20 }, { 76, 20 }, { 72, 20 }, { 68, 20 },
        { 64, 20 }, { 60, 20 }, { 57, 20 }, { 54, 20 }, { 51, 20 }, { 49, 20 }, { 47, 20 }, { 45, 20 }, { 44, 20 }, { 43, 20 } } },
    // experimental (owner, 16 Dec 10:10 PM): Purr's range in half the time, lopsided: the first 60 %
    // stays low and faint, the last 40 % swells to full
    { "Purr, quick", "Low, then a late swell", false, 15, {
        { 43, 20 }, { 44, 20 }, { 45, 20 }, { 47, 20 }, { 49, 20 }, { 51, 20 }, { 53, 20 }, { 56, 20 }, { 59, 20 }, { 72, 20 }, { 88, 20 }, { 103, 20 }, { 115, 20 }, { 123, 20 }, { 127, 20 } } },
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
        } else if (s->ms < (s->level > 0 ? HL_CLICK_MS : HL_MIN_STEP_MS)) return "step too short to feel";
    }
    if (hl_seq_ms(q) > HL_MAX_MS) return "too long";
    return 0;
}

bool hl_add_brake(const hl_seq_t *in, hl_seq_t *out, int level, int ms)
{
    hl_seq_t o = { .sharp = in->sharp };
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

hl_tune_t hl_tune_default(const hl_preset_t *p) { return (hl_tune_t){ 100, 100, p && p->brake ? 1 : 0, HL_SHARP_MID }; }
bool hl_tune_is_default(const hl_preset_t *p, const hl_tune_t *t)
{
    if (!t) return true;
    hl_tune_t d = hl_tune_default(p);
    return t->strength == d.strength && t->tempo == d.tempo && !!t->brake == !!d.brake && t->sharp == d.sharp;
}
hl_tune_t hl_tune_clamp(hl_tune_t t)
{
    if (t.strength > HL_STRENGTH_MAX) t.strength = HL_STRENGTH_MAX;
    if (t.tempo < HL_TEMPO_MIN) t.tempo = HL_TEMPO_MIN;
    if (t.tempo > HL_TEMPO_MAX) t.tempo = HL_TEMPO_MAX;
    t.brake = !!t.brake;
    if (t.sharp > 100) t.sharp = HL_SHARP_MID;
    return t;
}

void hl_tune_apply(const hl_preset_t *p, const hl_tune_t *tin, hl_seq_t *out)
{
    if (!out) return;
    if (!p || !tin) { *out = (hl_seq_t){ 0 }; return; }   // no such pattern: nothing to play, never a crash (17 Dec 1:06 PM)
    hl_tune_t t = hl_tune_clamp(*tin);
    int tempo = t.tempo;
    // slower, but never past 2 s: the tempo stops where the whole still fits
    while (tempo > 1) {
        int tot = 0;
        for (int i = 0; i < p->n; i++) {
            int ms = (p->s[i].ms * tempo + 50) / 100;
            int lo = p->s[i].ms < HL_MIN_STEP_MS ? p->s[i].ms : HL_MIN_STEP_MS;   // Click keeps its 6 ms
            tot += ms < lo ? lo : ms;
        }
        if (tot <= HL_MAX_MS) break;
        tempo--;
    }
    hl_seq_t q = { .n = p->n, .sharp = (int8_t)(t.sharp - HL_SHARP_MID) };
    for (int i = 0; i < p->n; i++) {
        int lv = p->s[i].level;
        if (lv > 0) {
            lv = (lv * t.strength + 50) / 100;
            if (lv > 127) lv = 127;
            if (lv < 1) lv = 1;   // a pulse stays a pulse (at 0 % it can't be felt)
        }
        int ms = (p->s[i].ms * tempo + 50) / 100;
        int lo = p->s[i].ms < HL_MIN_STEP_MS ? p->s[i].ms : HL_MIN_STEP_MS;
        q.s[i] = (hl_step_t){ (int16_t)lv, (uint16_t)(ms < lo ? lo : ms) };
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
    if (m.sharp > 100) m.sharp = HL_SHARP_MID;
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
    hl_seq_t q = { .sharp = (int8_t)(m.sharp - HL_SHARP_MID) };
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

int hl_sharp_hz(int off, int res)
{
    if (off < -50) off = -50;
    if (off > 50) off = 50;
    int hz = off < 0 ? res + (res - HL_SHARP_LO_HZ) * off / 50 : res + (HL_SHARP_HI_HZ - res) * off / 50;
    return hz < 25 ? 25 : hz > 300 ? 300 : hz;
}

static int s_wm_top = 7;
void hl_wm_set_unsigned(bool u) { s_wm_top = u ? 15 : 7; }
static int wm_amp(int level)   // 0..127 -> 0..7 (or 0..15), a pulse never rounds to silence
{
    if (level <= 0) return 0;
    int a = (level * s_wm_top + 63) / 127;
    return a < 1 ? 1 : a > s_wm_top ? s_wm_top : a;
}
static int wm_ticks(int ms)
{
    int t = (ms * 100 + HL_WM_TB_X100 / 2) / HL_WM_TB_X100;
    return t < 1 ? 1 : t;
}

int hl_wm_snippet(const hl_seq_t *q, uint8_t *out, int max)
{
    int n = 0, i = 0;
    while (i < q->n) {
        if (q->s[i].level < 0) { i++; continue; }   // a brake: the chip's rapid stop does it
        int a = wm_amp(q->s[i].level), ms = 0;
        while (i < q->n && q->s[i].level >= 0 && wm_amp(q->s[i].level) == a) ms += q->s[i++].ms;
        while (i < q->n && q->s[i].level < 0) i++;
        for (int t = wm_ticks(ms); t > 0; t -= 8) {
            int k = t > 8 ? 8 : t;
            if (n >= max) return -1;
            out[n++] = (uint8_t)(((k - 1) << 4) | (a & 0x0F));   // RMP 0: a step held k timebases
        }
    }
    return n;
}

int hl_wm_ms(const hl_seq_t *q)
{
    uint8_t b[HL_WM_SIZE];
    int n = hl_wm_snippet(q, b, HL_WM_SIZE), t = 0;
    for (int i = 0; i < n; i++) t += (b[i] >> 4 & 7) + 1;
    return n < 0 ? -1 : (t * HL_WM_TB_X100 + 50) / 100;
}

int hl_wm_build(const hl_seq_t *seqs, int n, int base, uint8_t mem[HL_WM_SIZE], int8_t *ids)
{
    static uint8_t snip[15][HL_WM_SIZE];   // 1.5 KB: off the caller's stack (one caller, at boot)
    int len[15], k = 0;
    for (int i = 0; i < n; i++) ids[i] = -1;
    for (int i = 0; i < n && k < 15; i++) {
        int l = hl_wm_snippet(&seqs[i], snip[k], HL_WM_SIZE);
        if (l <= 0) continue;
        // what the memory would hold with this one added: header 2 + a pointer each for snippets
        // and sequences, the snippets, and a frame per sequence (2 bytes from snippet id 8 on)
        int data = 0, frames = 0;
        for (int j = 0; j < k; j++) { data += len[j]; frames += j + 1 > 7 ? 2 : 1; }
        int total = 2 + 2 * (k + 1) + data + l + frames + (k + 1 > 7 ? 2 : 1);
        if (total > HL_WM_SIZE) continue;
        len[k] = l;
        ids[i] = (int8_t)k;
        k++;
    }
    memset(mem, 0, HL_WM_SIZE);
    mem[0] = (uint8_t)k;   // snippets (1..k; snippet 0 is the chip's own silence)
    mem[1] = (uint8_t)k;   // sequences (0..k-1): sequence j plays snippet j + 1
    int p = 2 + 2 * k;
    for (int j = 0; j < k; j++) {
        memcpy(mem + p, snip[j], len[j]);
        p += len[j];
        mem[2 + j] = (uint8_t)(base + p - 1);   // end pointers: where each one's last byte is
    }
    for (int j = 0; j < k; j++) {
        int id = j + 1;
        mem[p++] = (uint8_t)(id & 7);   // COMMAND_TYPE 0, gain 0 dB, timebase 5.44 ms, SNP_ID_L
        if (id > 7) mem[p++] = (uint8_t)(0x80 | (id >> 3 & 1));   // COMMAND_TYPE 1, SNP_ID_H
        mem[2 + k + j] = (uint8_t)(base + p - 1);
    }
    return p;
}

uint32_t hl_seq_hash(const hl_seq_t *q)
{
    uint32_t h = 2166136261u;
    const uint8_t *b = (const uint8_t *)q->s;
    for (int i = 0; i < q->n * (int)sizeof(hl_step_t); i++) h = (h ^ b[i]) * 16777619u;
    h = (h ^ (uint8_t)q->n) * 16777619u;
    return (h ^ (uint8_t)q->sharp) * 16777619u;
}

int hl_ramp_level(int step)
{
    if (step < 1) step = 1;
    if (step > HL_RAMP_STEPS) step = HL_RAMP_STEPS;
    return (127 * step + HL_RAMP_STEPS / 2) / HL_RAMP_STEPS;
}

const char *const HL_GROUP_NAME[HL_GRP_N] = { "INTERFACE", "SILENT SWITCH", "MUSIC", "CHAT AND ALERTS", "PURR AND YOURS" };
int hl_group(const char *name)
{
    static const struct { const char *n; int g; } G[] = {
        { "UI (every tap)", HL_GRP_UI }, { "Start", HL_GRP_UI }, { "Stop", HL_GRP_UI },
        { "Silent on", HL_GRP_SILENT }, { "Silent, three", HL_GRP_SILENT },
        { "Success", HL_GRP_CHAT }, { "Error", HL_GRP_CHAT }, { "Heartbeat", HL_GRP_CHAT }, { "Long", HL_GRP_CHAT },
    };
    for (size_t i = 0; i < sizeof(G) / sizeof(G[0]); i++) if (!strcmp(G[i].n, name)) return G[i].g;
    return HL_GRP_PURR;   // the purrs, saved ones and anything new
}

int hl_detent_pending(int pending, int steps, int cap)
{
    int n = pending + (steps > 0 ? steps : 0);
    return n > cap ? cap : n < 0 ? 0 : n;
}
