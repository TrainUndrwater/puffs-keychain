// Voice chat (beta): the strip's and the fold's maths and pixels (voicechat_logic.h). No LVGL, no
// ESP-IDF: the host tests compile this file as it is.
#include "voicechat_logic.h"
#include "ui_motion_curve.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

void vc_strip_reset(vc_strip_t *s, int64_t now_ms)
{
    memset(s->hist, 0, sizeof(s->hist));
    s->peak = 0;
    s->next_ms = now_ms + VC_STEP_MS;
    s->pow_sum = 0;
    s->pow_n = 0;
    s->floor_db = -60.0f;
    s->speech_db = -36.0f;
    s->last = 0;
    s->n = s->n_voiced = s->n_hi = s->n_dot = 0;
    s->sum_lvl = s->sum_db = 0;
    s->max_db = -90.0f;
    s->who = 0;
    s->other_floor = -60.0f;
    s->other_speech = -24.0f;
}

void vc_strip_who(vc_strip_t *s, int who)
{
    if (s->who == who) return;
    float f = s->floor_db, v = s->speech_db;
    s->floor_db = s->other_floor;
    s->speech_db = s->other_speech;
    s->other_floor = f;
    s->other_speech = v;
    s->who = (uint8_t)who;
    s->pow_sum = 0;                      // half a window of the other one isn't part of this
    s->pow_n = 0;
}

void vc_strip_feed_db(vc_strip_t *s, float dbfs)
{
    s->pow_sum += powf(10.0f, dbfs / 10.0f);   // back to mean-square power: the window's RMS is their mean
    s->pow_n++;
}

float vc_strip_level(vc_strip_t *s, float r)
{
    // the floor: down at once, up ~1.5 dB a second (a voice never pulls it up much in a few words)
    if (r < s->floor_db) s->floor_db = r < -90 ? -90 : r;
    else s->floor_db += 0.12f;
    float span = s->speech_db - s->floor_db;
    float gate = span * 0.25f < VC_LVL_GATE_DB ? span * 0.25f : VC_LVL_GATE_DB;
    float lo = s->floor_db + gate;
    bool voiced = r > lo && r > VC_LVL_SILENT_DB;
    // the speech level: the voiced windows' slow average (half the way each window in the first ~1 s,
    // then 10% up, 5% down); in pauses it drifts down ~0.6 dB a second
    if (voiced) {
        float k = s->n_voiced < 12 ? 0.5f : r > s->speech_db ? 0.10f : 0.05f;
        s->speech_db += k * (r - s->speech_db);
    } else s->speech_db -= 0.05f;
    if (s->speech_db < s->floor_db + VC_LVL_SPAN_MIN) s->speech_db = s->floor_db + VC_LVL_SPAN_MIN;
    float lvl = 0;
    if (voiced) {
        float d = r - s->speech_db;
        if (d <= 0) lvl = VC_LVL_SPEECH * clampf((r - lo) / (s->speech_db - lo), 0, 1);   // a long tail of short bars
        else if (d <= VC_LVL_OVER_DB) lvl = VC_LVL_SPEECH + (0.80f - VC_LVL_SPEECH) * sqrtf(d / VC_LVL_OVER_DB);
        else lvl = 0.80f + 0.20f * clampf((d - VC_LVL_OVER_DB) / 6.0f, 0, 1);
    }
    // the recording's numbers
    if (s->n < 65535) {
        s->n++;
        if (voiced) {
            s->n_voiced++;
            s->sum_lvl += lvl;
            s->sum_db += r;
        }
        if (lvl > 0.80f) s->n_hi++;
        if (lvl < 0.05f) s->n_dot++;
        if (r > s->max_db) s->max_db = r;
    }
    return lvl;
}

void vc_strip_feed(vc_strip_t *s, float level01)
{
    int v = (int)(clampf(level01, 0, 1) * 255.0f + 0.5f);
    if (v > s->peak) s->peak = (uint8_t)v;
}

int vc_strip_tick(vc_strip_t *s, int64_t now_ms)
{
    int n = 0;
    while (now_ms >= s->next_ms && n < VC_HIST) {
        memmove(s->hist, s->hist + 1, VC_HIST - 1);
        uint8_t v = s->peak;
        if (s->pow_n) {   // fed in dBFS: the window's RMS, placed by the tracking, eased a little toward the last
            float r = s->pow_sum > 0 ? 10.0f * log10f(s->pow_sum / s->pow_n) : -90.0f;
            int lv = (int)(vc_strip_level(s, r) * 255.0f + 0.5f);
            lv = (lv * 4 + s->last + 2) / 5;
            v = (uint8_t)(lv > 255 ? 255 : lv);
            s->last = v;
            s->pow_sum = 0;
            s->pow_n = 0;
        }
        s->hist[VC_HIST - 1] = v;
        s->peak = 0;   // a held tone keeps feeding it; a pause drops it to a dot
        s->next_ms += VC_STEP_MS;
        n++;
    }
    if (now_ms >= s->next_ms) s->next_ms = now_ms + VC_STEP_MS;   // a long stall: start again from now
    return n;
}

float vc_strip_frac(const vc_strip_t *s, int64_t now_ms)
{
    return clampf(1.0f - (float)(s->next_ms - now_ms) / VC_STEP_MS, 0, 1);
}

float vc_level_from_dbfs(float db) { return clampf((db + 60.0f) / 18.0f, 0, 1); }

// hist[i] sits at X0 + (i - 1) * pitch, plus one pitch that shrinks to nothing until the next push:
// the newest (i = VC_HIST - 1) slides in from just right of VC_RIGHT, the oldest slides out at the left
float vc_pill_x(int i, float frac) { return VC_X0 + (i - 1) * VC_PITCH + (1.0f - frac) * VC_PITCH; }
bool vc_pill_shown(float x) { return x >= VC_X0 - 6 && x <= VC_RIGHT + 6; }
float vc_pill_h(float level01, float w, float maxh) { return w + maxh * clampf(level01, 0, 1); }

float vc_pill_alpha(float x, float level01)
{
    float edge = clampf((x - VC_X0 + 6) / VC_FADE_PX, 0, 1);
    return edge * (level01 < VC_QUIET ? 0.5f : 1.0f);
}

float vc_ease(float t)
{
    return ui_motion_ease(t);   // the shared curve
}

void vc_fold_at(float e, float bx, float by, vc_fold_t *f)
{
    e = clampf(e, 0, 1);
    const float sx = VC_RIGHT - (VC_WAVE_PILLS - 1) * VC_PITCH / 2.0f, sy = VC_Y;   // the 24 newest pills' middle: 210.5 (233 until the 84 px glass)
    f->cx = sx + (bx - sx) * e;
    f->cy = sy + (by - sy) * e;
    f->pitch = VC_PITCH + (VC_FOLD_PITCH - VC_PITCH) * e;
    f->pill_w = VC_PILL_W + (VC_FOLD_PILL_W - VC_PILL_W) * e;
    f->maxh = VC_PILL_MAXH + (VC_FOLD_MAXH - VC_PILL_MAXH) * e;
    f->box_w = (VC_WAVE_PILLS - 1) * f->pitch + f->pill_w + 2 * VC_BUB_PAD_X;   // 247 -> 154
    f->box_h = VC_BUB_H;
    f->box_a = e;   // the bubble grows in around the pills
}

void vc_wave_from_strip(const vc_strip_t *s, uint8_t out[VC_WAVE_PILLS])
{
    memcpy(out, s->hist + (VC_HIST - VC_WAVE_PILLS), VC_WAVE_PILLS);
}

// ---------------------------------------------------------------- pixels
static inline void rgb_split(uint16_t c, float *r, float *g, float *b)
{
    *r = (float)(c >> 11);
    *g = (float)((c >> 5) & 63);
    *b = (float)(c & 31);
}
static inline uint16_t rgb_join(float r, float g, float b)
{
    int R = (int)(r + 0.5f), G = (int)(g + 0.5f), B = (int)(b + 0.5f);
    if (R > 31) R = 31;
    if (G > 63) G = 63;
    if (B > 31) B = 31;
    return (uint16_t)((R << 11) | (G << 5) | B);
}

void vc_capsule(uint16_t *rgb, uint8_t *a, int w, int h, float x0, float y0, float x1, float y1,
                float r, uint16_t col, float alpha)
{
    if (alpha <= 0) return;
    int xa = (int)floorf(fminf(x0, x1) - r - 1), xb = (int)ceilf(fmaxf(x0, x1) + r + 1);
    int ya = (int)floorf(fminf(y0, y1) - r - 1), yb = (int)ceilf(fmaxf(y0, y1) + r + 1);
    if (xa < 0) xa = 0;
    if (ya < 0) ya = 0;
    if (xb > w - 1) xb = w - 1;
    if (yb > h - 1) yb = h - 1;
    float dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
    float sr, sg, sb;
    rgb_split(col, &sr, &sg, &sb);
    // Only the edge needs a square root and a blend (29 Dec: the voice message's fold, 252 x 52 every frame, spent about
    // as long here as in drawing). Inside, a pixel is the colour; outside, nothing
    float ix = dx != 0 ? 1 / dx : 0, iy = dy != 0 ? 1 / dy : 0;
    float far = r + 0.5f, near = r - 0.5f, far2 = far * far, near2 = near > 0 ? near * near : -1;
    uint8_t in_a = (uint8_t)((alpha > 1 ? 1 : alpha) * 255.0f + 0.5f);
    for (int y = ya; y <= yb; y++) {
        float py = y + 0.5f;
        for (int x = xa; x <= xb; x++) {
            float px = x + 0.5f, t = 0;
            if (dx == 0) t = (py - y0) * iy;
            else if (dy == 0) t = (px - x0) * ix;
            else t = ((px - x0) * dx + (py - y0) * dy) / len2;
            t = clampf(t, 0, 1);
            float qx = px - (x0 + t * dx), qy = py - (y0 + t * dy), q2 = qx * qx + qy * qy;
            if (q2 >= far2) continue;
            size_t k = (size_t)y * w + x;
            if (q2 <= near2 && (alpha >= 1 || (a && !a[k]))) {   // all of it, over anything; or see-through over nothing
                rgb[k] = col;
                if (a) a[k] = in_a;
                continue;
            }
            float cov = far - sqrtf(q2);
            if (cov <= 0) continue;
            float sa = (cov > 1 ? 1 : cov) * alpha;
            float dr, dg, db;
            rgb_split(rgb[k], &dr, &dg, &db);
            if (!a) {   // over black (opaque picture)
                rgb[k] = rgb_join(sr * sa + dr * (1 - sa), sg * sa + dg * (1 - sa), sb * sa + db * (1 - sa));
                continue;
            }
            float da = a[k] / 255.0f, oa = sa + da * (1 - sa);
            if (oa <= 0) continue;
            float kd = da * (1 - sa) / oa, ks = sa / oa;
            rgb[k] = rgb_join(sr * ks + dr * kd, sg * ks + dg * kd, sb * ks + db * kd);
            a[k] = (uint8_t)(oa * 255.0f + 0.5f);
        }
    }
}

void vc_pills(uint16_t *rgb, uint8_t *a, int w, int h, const uint8_t *lv, int n, float cx, float cy,
              float pitch, float pw, float maxh, uint16_t col)
{
    float x = cx - (n - 1) * pitch / 2.0f, r = pw / 2.0f;
    for (int k = 0; k < n; k++, x += pitch) {
        float ph = vc_pill_h(lv[k] / 255.0f, pw, maxh), half = ph / 2.0f - r;
        vc_capsule(rgb, a, w, h, x, cy - half, x, cy + half, r, col, 1.0f);
    }
}

void vc_downscale565(const uint16_t *src, int stride, int sw, int sh, uint16_t *dst, int dw, int dh)
{
    for (int y = 0; y < dh; y++) {
        int y0 = y * sh / dh, y1 = (y + 1) * sh / dh;
        if (y1 <= y0) y1 = y0 + 1;
        for (int x = 0; x < dw; x++) {
            int x0 = x * sw / dw, x1 = (x + 1) * sw / dw;
            if (x1 <= x0) x1 = x0 + 1;
            uint32_t r = 0, g = 0, b = 0, n = 0;
            for (int yy = y0; yy < y1; yy++)
                for (int xx = x0; xx < x1; xx++) {
                    uint16_t c = src[(size_t)yy * stride + xx];
                    r += c >> 11;
                    g += (c >> 5) & 63;
                    b += c & 31;
                    n++;
                }
            dst[(size_t)y * dw + x] = (uint16_t)(((r / n) << 11) | ((g / n) << 5) | (b / n));
        }
    }
}

bool vc_bar_away(bool away, bool in_chat, bool leaving, bool all_up, bool going)
{
    if (!in_chat) return away;
    if (leaving) return true;
    return away && (going || !all_up);
}

bool vc_can_pause(bool phase_idle, bool talk_busy, bool listen_raw, bool handsfree, bool pal_talking, bool pal_settled)
{
    return phase_idle && !talk_busy && !listen_raw && !handsfree && !pal_talking && pal_settled;
}

bool vc_strip_face_sync(bool on_home, int64_t now_ms, int64_t face_seen_ms)
{
    return on_home && face_seen_ms > 0 && now_ms - face_seen_ms < VC_FACE_SYNC_MS;
}

vc_wave_t vc_wave_face_step(int64_t now_ms, int64_t last_ms, int64_t face_ms, int64_t fold_ms, bool face_waiting, int hz)
{
    if (fold_ms > 0) {   // on the next face frame: it comes, or it's late and the band goes on its own
        if (face_waiting) return VC_WAVE_WAIT;
        return now_ms - fold_ms >= VC_WAVE_FOLD_MAX_MS ? VC_WAVE_NOW : VC_WAVE_WAIT;
    }
    if (hz < 1) hz = 1;
    if (now_ms - last_ms < 1000 / hz - 4) return VC_WAVE_WAIT;   // (the 16 ms tick: every tick at 60, every other at 30)
    if (face_waiting) return VC_WAVE_FOLD;
    int64_t d = now_ms - face_ms;
    if (face_ms > 0 && d >= VC_FACE_FRAME_MS - VC_WAVE_GUARD_MS && d < VC_FACE_FRAME_MS + VC_WAVE_GUARD_MS)
        return VC_WAVE_FOLD;   // a face frame is due: with it, not just ahead of its TE wait
    return VC_WAVE_NOW;
}

bool vc_strip_rect(const uint8_t *hist, float frac, int r[4])
{
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f, rad = VC_PILL_W / 2.0f, cy = VC_Y - VC_BAND_Y;
    for (int i = 0; i < VC_HIST; i++) {
        float x = vc_pill_x(i, frac);
        if (!vc_pill_shown(x)) continue;
        float half = vc_pill_h(hist[i] / 255.0f, VC_PILL_W, VC_PILL_MAXH) / 2.0f;   // (the cap's radius included)
        x -= VC_BAND_X;
        if (x - rad < x0) x0 = x - rad;
        if (x + rad > x1) x1 = x + rad;
        if (cy - half < y0) y0 = cy - half;
        if (cy + half > y1) y1 = cy + half;
    }
    if (x1 < x0) return false;
    int a = (int)floorf(x0) - 1, b = (int)floorf(y0) - 1, c = (int)ceilf(x1) + 1, d = (int)ceilf(y1) + 1;
    r[0] = a < 0 ? 0 : a;
    r[1] = b < 0 ? 0 : b;
    r[2] = c > VC_BAND_W - 1 ? VC_BAND_W - 1 : c;
    r[3] = d > VC_BAND_H - 1 ? VC_BAND_H - 1 : d;
    return true;
}

bool vc_pal_live_due(bool rec, bool in_chat, bool have_pal, bool shown, bool covered, bool call, bool drawing)
{
    return rec && !in_chat && have_pal && shown && !covered && !(call && drawing);
}

size_t vc_pack_rows(const uint16_t *px, int w, int h, uint8_t *out)
{
    size_t o = 0;
    for (int y = 0; y < h; y++) {
        const uint16_t *r = px + (size_t)y * w;
        int x0 = 0, x1 = w;
        while (x0 < w && !r[x0]) x0++;
        while (x1 > x0 && !r[x1 - 1]) x1--;
        int n = x1 - x0;
        if (!n) x0 = 0;
        out[o++] = (uint8_t)x0; out[o++] = (uint8_t)(x0 >> 8);
        out[o++] = (uint8_t)n; out[o++] = (uint8_t)(n >> 8);
        memcpy(out + o, r + x0, (size_t)n * 2);
        o += (size_t)n * 2;
    }
    return o;
}

bool vc_unpack_rows(const uint8_t *in, size_t len, uint16_t *px, int w, int h)
{
    size_t o = 0;
    for (int y = 0; y < h; y++) {
        if (o + 4 > len) return false;
        int x0 = in[o] | in[o + 1] << 8, n = in[o + 2] | in[o + 3] << 8;
        o += 4;
        if (x0 + n > w || o + (size_t)n * 2 > len) return false;
        uint16_t *r = px + (size_t)y * w;
        memset(r, 0, (size_t)x0 * 2);
        memcpy(r + x0, in + o, (size_t)n * 2);
        memset(r + x0 + n, 0, (size_t)(w - x0 - n) * 2);
        o += (size_t)n * 2;
    }
    return true;
}

static bool dark565(uint16_t c) { return (c >> 11) <= 3 && ((c >> 5) & 63) <= 7 && (c & 31) <= 3; }

void vc_bg_mask(const uint16_t *px, int w, int h, uint8_t *a, uint32_t *stack)
{
    size_t n = (size_t)w * h, top = 0;
    memset(a, 255, n);
    // each pixel goes on the stack at most once (marked as it goes on), so n entries are enough
#define VC_PUSH(i) do { uint32_t j_ = (i); if (a[j_] && dark565(px[j_])) { a[j_] = 0; stack[top++] = j_; } } while (0)
    for (int x = 0; x < w; x++) { VC_PUSH((uint32_t)x); VC_PUSH((uint32_t)((h - 1) * w + x)); }
    for (int y = 1; y < h - 1; y++) { VC_PUSH((uint32_t)(y * w)); VC_PUSH((uint32_t)(y * w + w - 1)); }
    while (top) {
        uint32_t i = stack[--top];
        int x = (int)(i % w), y = (int)(i / w);
        if (x > 0) VC_PUSH(i - 1);
        if (x < w - 1) VC_PUSH(i + 1);
        if (y > 0) VC_PUSH(i - w);
        if (y < h - 1) VC_PUSH(i + w);
    }
#undef VC_PUSH
    (void)n;
}

int vc_face_scale(int pal_w, int want_w)
{
    if (pal_w <= 0) return 256;
    int s = want_w * 256 / pal_w;
    if (s > 256 || s >= 256 * 85 / 100) s = 256;
    return s;
}


static int clock_glyph(char c) { return c >= '0' && c <= '9' ? c - '0' : c == ':' ? 10 : -1; }

int vc_clock_width(const char *text, const vc_glyph_t *g, int letter_space)
{
    int w = 0, n = 0;
    for (const char *p = text; p && *p; p++) {
        int i = clock_glyph(*p);
        if (i < 0) continue;
        w += g[i].adv + (n++ ? letter_space : 0);
    }
    return w;
}

int vc_clock_render(const char *text, const vc_glyph_t *g, const uint8_t *bm, int letter_space,
                    int lh, int base, uint8_t *a, int aw)
{
    int w = vc_clock_width(text, g, letter_space);
    if (w <= 0 || w > aw) return 0;
    memset(a, 0, (size_t)aw * lh);
    int pen = 0, baseline = lh - base;
    for (const char *p = text; *p; p++) {
        int i = clock_glyph(*p);
        if (i < 0) continue;
        const vc_glyph_t *d = &g[i];
        int x0 = pen + d->ox, y0 = baseline - d->h - d->oy;
        for (int y = 0; y < d->h; y++)
            for (int x = 0; x < d->w; x++) {
                int X = x0 + x, Y = y0 + y;
                if (X < 0 || X >= w || Y < 0 || Y >= lh) continue;
                uint32_t k = (uint32_t)y * d->w + x;
                uint8_t v = bm[d->bitmap + k / 2];
                v = (k & 1) ? (v & 15) : (v >> 4);
                uint8_t o = (uint8_t)(v * 17);
                if (o > a[(size_t)Y * aw + X]) a[(size_t)Y * aw + X] = o;
            }
        pen += d->adv + letter_space;
    }
    return w;
}

static int glyph_px(const vc_glyph_t *d, const uint8_t *bm, int x, int y)   // 0..255; 0 outside the box
{
    if (x < 0 || y < 0 || x >= d->w || y >= d->h) return 0;
    uint32_t k = (uint32_t)y * d->w + x;
    uint8_t v = bm[d->bitmap + k / 2];
    return ((k & 1) ? (v & 15) : (v >> 4)) * 17;
}

int vc_clock_render_scaled(const char *text, const vc_glyph_t *g, const uint8_t *bm, int letter_space,
                           int lh, int base, int pct, uint8_t *a, int aw)
{
    int fw = vc_clock_width(text, g, letter_space);
    int w = fw * pct / 100, h = lh * pct / 100;
    if (fw <= 0 || w > aw) return 0;
    memset(a, 0, (size_t)aw * h);
    float f = 100.0f / pct;   // font pixels per picture pixel
    int pen = 0, baseline = lh - base;
    for (const char *p = text; *p; p++) {
        int i = clock_glyph(*p);
        if (i < 0) continue;
        const vc_glyph_t *d = &g[i];
        int gx = pen + d->ox, gy = baseline - d->h - d->oy;   // the glyph's box, in font pixels
        int X0 = (int)(gx / f), X1 = (int)((gx + d->w) / f) + 1, Y0 = (int)(gy / f), Y1 = (int)((gy + d->h) / f) + 1;
        for (int Y = Y0 < 0 ? 0 : Y0; Y < Y1 && Y < h; Y++) {
            float ya = Y * f, yb = ya + f;
            for (int X = X0 < 0 ? 0 : X0; X < X1 && X < w; X++) {
                float xa = X * f, xb = xa + f, sum = 0;
                for (int sy = (int)ya; sy < yb; sy++) {
                    float wy = (sy + 1 < yb ? sy + 1 : yb) - (sy > ya ? sy : ya);
                    for (int sx = (int)xa; sx < xb; sx++) {
                        float wx = (sx + 1 < xb ? sx + 1 : xb) - (sx > xa ? sx : xa);
                        sum += glyph_px(d, bm, sx - gx, sy - gy) * wx * wy;
                    }
                }
                int o = (int)(sum / (f * f) + 0.5f);
                uint8_t *q = &a[(size_t)Y * aw + X];
                if (o > 255) o = 255;
                if (o > *q) *q = (uint8_t)o;   // (neighbours overlap a little: the brighter, as the label did)
            }
        }
        pen += d->adv + letter_space;
    }
    return w;
}

uint32_t vc_clock_tint(uint32_t stop, uint32_t pal)
{
    float sr = (stop >> 16) & 255, sg = (stop >> 8) & 255, sb = stop & 255;
    float pr = (pal >> 16) & 255, pg = (pal >> 8) & 255, pb = pal & 255;
    float sl = 0.299f * sr + 0.587f * sg + 0.114f * sb, pl = 0.299f * pr + 0.587f * pg + 0.114f * pb;
    if (pl < 1) return stop;
    float mx = pr > pg ? (pr > pb ? pr : pb) : (pg > pb ? pg : pb), mn = pr < pg ? (pr < pb ? pr : pb) : (pg < pb ? pg : pb);
    float sat = (mx - mn) / mx;                   // 0 grey .. 1 pure colour
    float k = VC_TINT_MIX * clampf(sat * 2.0f, 0, 1);
    float g = sl / pl;                            // the pal's hue at the stop's lightness (readable as before)
    float r = sr + k * (clampf(pr * g, 0, 255) - sr), gg = sg + k * (clampf(pg * g, 0, 255) - sg), b = sb + k * (clampf(pb * g, 0, 255) - sb);
    return ((uint32_t)(r + 0.5f) << 16) | ((uint32_t)(gg + 0.5f) << 8) | (uint32_t)(b + 0.5f);
}

bool vc_tap_counts(int x0, int y0, int x1, int y1, int cx, int cy, int half)
{
    int dx = x1 - x0, dy = y1 - y0;
    if (dx * dx + dy * dy >= VC_TAP_SLOP * VC_TAP_SLOP) return false;   // a slide, not a tap
    return x1 >= cx - half && x1 <= cx + half && y1 >= cy - half && y1 <= cy + half;
}

bool vc_puffs_speaks(bool playing, float puffs_db) { return playing && puffs_db > VC_PUFFS_AUDIBLE_DB; }

int vc_face_top(int pal_w, int pal_h, int scale, int pal_top, int scene_bottom)
{
    if (pal_w <= VC_SCENE_MIN_W) return pal_top;   // the pals measure 203..341 px wide; the scenes 358+
    return scene_bottom - pal_h * scale / 256;
}

int vc_face_scale_for(int pal_w, int pal_want, int scene_want)
{
    if (pal_w > VC_FULL_SCENE_W) return 256;   // a full-screen scene (466 px frame) keeps its own size: edge to edge (23 Dec)
    if (pal_w > VC_SCENE_MIN_W && scene_want > 0) return scene_want * 256 / pal_w;   // a scene: always its set width
    return vc_face_scale(pal_w, pal_want);
}

int vc_still_frame(int frames)
{
    return frames > 2 ? frames / 2 : 0;
}

int vc_boot_face_mode(int freezes_in_a_row)
{
    return freezes_in_a_row >= 2 ? 2 : freezes_in_a_row == 1 ? 1 : 0;
}

bool vc_profile_line(const char *text, const char *face, char *out, size_t n)
{
    if (!text || !face || !*face || !out || !n) return false;
    size_t fl = strlen(face);
    for (const char *l = text; *l; ) {
        const char *e = strchr(l, '\n');
        size_t len = e ? (size_t)(e - l) : strlen(l);
        while (len && (*l == ' ' || *l == '\t')) { l++; len--; }
        if (len > fl && !strncmp(l, face, fl) && (l[fl] == ' ' || l[fl] == '\t')) {
            const char *w = l + fl;
            size_t wl = len - fl;
            const char *hash = memchr(w, '#', wl);
            if (hash) wl = (size_t)(hash - w);
            if (wl >= n) wl = n - 1;
            memcpy(out, w, wl);
            out[wl] = 0;
            return true;
        }
        if (!e) break;
        l = e + 1;
    }
    return false;
}

static bool word(const char *line, const char *key, int *v)
{
    size_t kl = strlen(key);
    for (const char *p = line; p && *p; p++) {
        if ((p == line || p[-1] == ' ' || p[-1] == '\t') && !strncmp(p, key, kl) && p[kl] == '=') {
            char *end;
            long x = strtol(p + kl + 1, &end, 10);
            if (end == p + kl + 1 || x < -2000 || x > 2000) return false;
            *v = (int)x;
            return true;
        }
    }
    return false;
}

int vc_profile_start(const char *line, int frames)
{
    int v;
    return line && word(line, "start", &v) && v > 0 && v < frames ? v : 0;
}

vc_place_t vc_place(int pw, int ph, const char *line, int pal_w_want, int pal_top, int scene_w, int scene_bottom)
{
    vc_place_t r = { 256, pal_top, 0 };
    if (pw <= 0 || ph <= 0) return r;
    r.scale = vc_face_scale_for(pw, pal_w_want, scene_w);
    r.top = vc_face_top(pw, ph, r.scale, pal_top, scene_bottom);
    if (!line || !*line) return r;
    int bottom = r.top + ph * r.scale / 256, v;
    if (word(line, "grow", &v) && v >= 50 && v <= 200) r.scale = r.scale * v / 100;
    if (word(line, "width", &v) && v >= 50 && v <= 700) r.scale = v * 256 / pw;
    int h = ph * r.scale / 256;
    r.top = bottom - h;   // grown or sized: the foot stays
    if (word(line, "bottom", &v) && v >= 0 && v <= 700) r.top = v - h;
    if (word(line, "top", &v) && v >= -300 && v <= 466) r.top = v;
    if (word(line, "dx", &v) && v >= -233 && v <= 233) r.dx = v;
    return r;
}

void vc_box_row(const uint16_t *px, int x0, int n, int *bx0, int *bx1)
{
    for (int i = (x0 & 1); i < n; i += 2) {   // even x on the frame
        if (!vc_lit565(px[i])) continue;
        int x = x0 + i;
        if (x < *bx0) *bx0 = x;
        if (x > *bx1) *bx1 = x;
    }
}

void vc_clock_text(int hour24, int min, char *buf, size_t n)
{
    int h = ((hour24 % 24) + 24) % 24 % 12;
    snprintf(buf, n, "%d:%02d", h ? h : 12, ((min % 60) + 60) % 60);
}
