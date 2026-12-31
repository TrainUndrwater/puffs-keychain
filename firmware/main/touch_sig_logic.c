#include "touch_sig_logic.h"
#include <string.h>
#include <math.h>

bool tsig_may_send(const uint8_t *b, size_t n)
{
    if (n == 3) return b[0] == 0x00 && b[1] == 0x05 && b[2] == 0x00;   // "read done"
    if (n != 2) return false;
    switch (b[0] << 8 | b[1]) {
    case TSIG_M_INFO: case TSIG_M_NORMAL: case TSIG_M_RAW: case TSIG_M_DIFF: case TSIG_M_HELLO:
    case TSIG_R_INFO: case TSIG_R_STATE: case TSIG_R_MAP: case TSIG_R_RX: case TSIG_R_TX: case TSIG_R_TOUCH: return true;
    }
    return false;
}
static uint16_t le16(const uint8_t *b) { return (uint16_t)(b[0] | b[1] << 8); }
static uint32_t le32(const uint8_t *b) { return le16(b) | (uint32_t)le16(b + 2) << 16; }
bool tsig_info(const uint8_t b[TSIG_INFO], tsig_info_t *i)
{
    *i = (tsig_info_t){ .tx = le16(b), .rx = b[2], .keys = b[3], .res_x = le16(b + 4), .res_y = le16(b + 6), .check = le32(b + 8),
                        .project = le16(b + 16), .type = le16(b + 18), .fw = le32(b + 20), .sum = le32(b + 24) };
    return (i->check >> 16) == 0xCACA && (i->type == 0x9217 || i->type == 0x9220) && i->tx && i->rx &&
           i->tx <= TSIG_LINES && i->rx <= TSIG_LINES && i->tx * i->rx <= TSIG_MAX;
}
int16_t tsig_val(const uint8_t *b, bool big) { return (int16_t)(big ? b[0] << 8 | b[1] : b[1] << 8 | b[0]); }
bool tsig_big_first(const uint8_t *b, int n)
{
    int64_t sum[2] = { 0, 0 };
    for (int i = 0; i < n; i++) for (int o = 0; o < 2; o++) { int v = tsig_val(b + 2 * i, o); sum[o] += v < 0 ? -v : v; }
    return sum[1] < sum[0];
}
tsig_mark_t tsig_mark(const uint8_t *b, int n, bool big, int floor)
{
    tsig_mark_t m = { 0, 0, 0, -1 };
    for (int i = 0; i < n; i++) {
        int v = tsig_val(b + 2 * i, big);
        if (v > floor) m.total += v;
        if (v > m.peak) { m.peak = v; m.at = i; }
    }
    for (int i = 0; i < n; i++) if (tsig_val(b + 2 * i, big) * 4 > m.peak) m.count++;
    return m;
}

void tsig_centre(const uint8_t *b, int tx, int rx, bool big, int floor, float *x, float *y)
{
    float w = 0, sx = 0, sy = 0;
    for (int i = 0; i < tx * rx; i++) {
        int v = tsig_val(b + 2 * i, big);
        if (v <= floor) continue;
        w += v; sx += (float)(i / rx) * v; sy += (float)(i % rx) * v;
    }
    *x = w > 0 ? sx / w * 466 / tx : 0;
    *y = w > 0 ? sy / w * 466 / rx : 0;
}

static tr_rule_t s_rule = { TR_CLIMB, TR_SHIFT, 0 };
bool tr_rule_ok(tr_rule_t r) { return r.climb >= 50 && r.climb <= 200 && r.shift >= 30 && r.shift <= 150 && (!r.now || (r.now >= 1500 && r.now <= 6000)); }
bool tr_rule_set(tr_rule_t r)
{
    if (!tr_rule_ok(r)) return false;
    s_rule = r;
    return true;
}
tr_rule_t tr_rule(void) { return s_rule; }
bool tr_feed(tr_press_t *p, int ms, int total, float x, float y)
{
    if (!p->n) { p->x0 = x; p->y0 = y; }
    p->ms = ms;
    p->r[p->n++ % TR_KEEP].ms = ms;
    p->r[(p->n - 1) % TR_KEEP].total = total;
    p->r[(p->n - 1) % TR_KEEP].x = x;
    p->r[(p->n - 1) % TR_KEEP].y = y;
    float from = hypotf(x - p->x0, y - p->y0);
    if (ms <= TSIG_LAND_MS && from > TR_MOVE_PX) p->moved = true;
    if (from > TR_SWIPE_PX) p->swiped = true;
    int at = (p->n - 1) % TR_KEEP;
    p->r[at].mean = 0;
    if (ms >= TR_FROM_MS) {                // this stretch
        int64_t sum = 0;
        int many = 0, from_ms = ms;
        for (int i = 0; i < TR_KEEP && i < p->n; i++) {
            int k = (p->n - 1 - i) % TR_KEEP;
            if (p->r[k].ms < TR_FROM_MS || ms - p->r[k].ms > TR_MEAN_MS) break;
            sum += p->r[k].total;
            many++;
            from_ms = p->r[k].ms;
        }
        if (ms - from_ms >= TR_MEAN_MS * 7 / 10) p->r[at].mean = (int)(sum / many) > 0 ? (int)(sum / many) : 1;
    }
    if (!p->r[at].mean) { p->bx = x; p->by = y; return false; }
    if (!p->first) { p->first = p->r[at].mean; p->first_ms = ms; }
    if (!p->base || p->r[at].mean < p->base) p->base = p->r[at].mean;
    float slide = hypotf(x - p->bx, y - p->by);
    if (slide > p->slide) p->slide = slide;
    const int mean = p->r[at].mean;
    int low = mean, then = at;             // the lowest within the climb's time; the oldest within the shift's
    for (int i = 1; i < TR_KEEP && i < p->n; i++) {
        int k = (p->n - 1 - i) % TR_KEEP;
        if (!p->r[k].mean || ms - p->r[k].ms > TR_WIN_MS) break;
        if (ms - p->r[k].ms <= TR_CLIMB_MS && p->r[k].mean < low) low = p->r[k].mean;
        then = k;
    }
    p->climb = (int)(1000LL * (mean - low) / (low > TR_FIRM ? low : TR_FIRM));
    p->shift = hypotf(x - p->r[then].x, y - p->r[then].y);
    const int a = p->climb * 1000 / s_rule.climb, b = (int)(p->shift * 10000 / s_rule.shift);
    p->near = a < b ? a : b;               // both are needed: the one that lags
    bool still = true;                     // a firm slide is as strong as a hard press: that one is told by staying where it is
    for (int i = 1; i < TR_KEEP && i < p->n && still; i++) {
        int k = (p->n - 1 - i) % TR_KEEP;
        if (ms - p->r[k].ms > TR_STILL_MS) break;
        still = hypotf(x - p->r[k].x, y - p->r[k].y) < TR_STILL_PX;
    }
    if (p->near > 1000 || (s_rule.now && still && ms <= p->first_ms + TR_NOW_MS && mean >= s_rule.now)) p->near = 1000;
    if (p->near > p->most) { p->most = p->near; p->most_ms = ms; }
    if (p->climb > p->top_climb) p->top_climb = p->climb;
    if (p->shift > p->top_shift) p->top_shift = p->shift;
    if (p->fired || p->moved || p->swiped || p->near < 1000) return false;
    p->fired = true;
    p->fired_ms = ms;
    return true;
}
bool tr_quiet(const tr_press_t *p) { return p->base && !p->fired && !p->moved && !p->swiped; }
bool tr_tap(const tr_press_t *p) { return p->n && p->ms < TR_TAP_MS && !p->moved && !p->swiped; }

static const char TM_ORDER[] = "NHTSPHNTHSNFHTNSHTNP" "HNFTHSNPHTNSFHNTSNHT";
void tm_new(tm_ask_t *a) { *a = (tm_ask_t){ .of = TM_ASKS }; }
int tm_now(const tm_ask_t *a)
{
    static const char K[] = " PFNHTS";
    return a->n < a->of && a->n < TM_ASKS ? (int)(strchr(K, TM_ORDER[a->n]) - K) : TM_NONE;
}
void tm_place(const tm_ask_t *a, int *x, int *y)
{
    static const int16_t AT[][2] = { { 233, 250 }, { 112, 240 }, { 354, 240 }, { 233, 300 }, { 160, 290 }, { 306, 200 } };
    int nth = 0;                           // of its kind: every other one in the middle, the rest go round
    for (int i = 0; i < a->n && a->n < TM_ASKS; i++) nth += TM_ORDER[i] == TM_ORDER[a->n];
    const int k = nth % 2 ? 1 + (nth / 2 + a->n) % 5 : 0;
    *x = AT[k][0];
    *y = AT[k][1];
}
int tm_judge(int asked, const tm_press_t *p)
{
    if (asked == TM_SLIDE) return TM_OK;
    if (p->swiped) return TM_AGAIN;
    if (asked == TM_TAP) return p->ms > TM_TAP_MS ? TM_AGAIN : TM_OK;
    return p->ms < (asked == TM_HOLD ? TM_HOLD_MS : asked == TM_NOW ? TM_NOW_MS : TM_PUSH_MS) ? TM_AGAIN : TM_OK;
}

bool tr_push(tr_press_t *p, int ms, int total, float x, float y)
{
    if (tr_feed(p, ms, total, x, y)) return true;
    const int mean = p->r[(p->n - 1) % TR_KEEP].mean;
    if (mean && !p->fired && !p->moved && !p->swiped) {
        int least = mean;
        for (int i = 1; i < TR_KEEP && i < p->n; i++) {
            const int q = (p->n - 1 - i) % TR_KEEP;
            if (!p->r[q].mean || ms - p->r[q].ms > PF_SLOW_MS) break;
            if (p->r[q].mean < least) least = p->r[q].mean;
        }
        const int up = (int)(1000LL * (mean - least) / (least > TR_FIRM ? least : TR_FIRM)) * 1000 / s_rule.climb, side = (int)(p->shift * 10000 / s_rule.shift);
        const int a = up * 1000 / PF_CLIMB_SHARE, near = a < side ? a < 1000 ? a : 1000 : side < 1000 ? side : 1000;   // the one that lags
        if (near > p->near) p->near = near;
        if (near > p->most) { p->most = near; p->most_ms = ms; }
        if (near == 1000) { p->fired = true; p->fired_ms = ms; return true; }
    }
    return false;
}
int pf_feed(pf_t *f, int ms, const tsig_mark_t *k, float x, float y)
{
    if (k->peak <= PF_FLOOR) {
        f->up++;
        if (!f->reads) return f->up >= PF_UNSEEN ? PF_UNSEEN_END : PF_ON;
        return f->up >= 2 ? PF_LIFTED : PF_ON;
    }
    f->up = 0;
    if (!f->reads++) { f->x0 = x; f->y0 = y; }
    const bool pushed = tr_push(&f->p, ms, k->total, x, y);
    const tr_press_t *p = &f->p;
    int low = k->total, then = (p->n - 1) % TR_KEEP;
    for (int i = 1; i < TR_KEEP && i < p->n; i++) {
        const int q = (p->n - 1 - i) % TR_KEEP;
        if (ms - p->r[q].ms > PF_MOVE_MS) break;
        if (p->r[q].total < low) low = p->r[q].total;
        then = q;
    }
    const bool grew = 1000LL * (k->total - low) >= (long long)PF_MOVE_UP * (low > TR_FIRM ? low : TR_FIRM);
    if (!grew && hypotf(x - p->r[then].x, y - p->r[then].y) >= PF_MOVE_PX) f->slid = ms;
    if (pushed) {
        if (!f->slid || ms - f->slid > PF_MOVE_MS) return PF_PUSHED;
        f->p.fired = false;                // it's under way: not now
    }
    if (hypotf(x - f->x0, y - f->y0) > PF_FAR_PX) return PF_MOVED;
    return ms >= PF_MOST_MS ? PF_LATE : PF_ON;
}

int tsig_touch(const uint8_t b[10])
{
    if (b[6] != 0xAB) return TG_UNKNOWN;   // (not a report)
    return (b[5] & 0x7F) && (b[0] & 0x0F) == 6 ? TG_FINGER : TG_UP;
}
bool tg_down(tg_t *g, int64_t now, bool away, bool down, int x, int y, int (*ask)(void))
{
    if (away) { g->doubt = true; g->gone = false; g->since = 0; return down; }
    if (!down) { g->down = g->doubt = g->gone = false; return false; }
    if (!g->down || x != g->x || y != g->y) {   // news: it's there
        const bool fresh = g->down;             // (the first word after a stay is the one from before it)
        g->down = true;
        g->x = x;
        g->y = y;
        g->still = now;
        if (fresh) { g->doubt = g->gone = false; return true; }
    }
    if (g->gone) return false;
    if (!g->doubt && now - g->still < TG_STILL_MS * 1000LL) return true;
    if (!g->doubt || !g->since) { g->doubt = true; g->since = now; g->up = 0; }
    const int a = ask();
    if (a == TG_FINGER) { g->doubt = false; g->still = now; g->since = 0; return true; }
    if (a == TG_UP && !g->up) g->up = now;
    if (a != TG_UP) g->up = 0;
    if ((g->up && now - g->up >= TG_UP_MS * 1000LL) || now - g->since >= TG_NONE_MS * 1000LL) { g->gone = true; g->doubt = false; g->since = 0; return false; }
    return true;
}
