#include "heap_rec.h"
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define T_MAX ((1u << 20) - 1)   // 17 min: later ones say that
#define W_MAX ((1u << 14) - 1)

static uint32_t at4(const hr_t *r, uintptr_t p) { return (uint32_t)((p - r->base) >> 2) & 0x1FFFFF; }
static uint64_t pack(uint32_t ms, uint32_t at, uint32_t size4, unsigned op)
{
    return (uint64_t)(ms > T_MAX ? T_MAX : ms) << 44 | (uint64_t)(at & 0x1FFFFF) << 23 | (uint64_t)(size4 & 0x1FFFFF) << 2 | op;
}
#define NO_T(e) ((e) & ((1ull << 44) - 1))   // what and where, without when

void hr_init(hr_t *r)
{
    memset(r, 0, sizeof(*r));
    r->step = 1;
    r->most = HR_BIG - HR_BIG_AFTER;
}
void hr_from(hr_t *r, uintptr_t heap_start) { r->base = heap_start & ~(uintptr_t)0xFFFF; }
static bool put(hr_t *r, uint64_t e, int most)
{
    if (r->n >= most) return false;
    r->big[r->n++] = e;
    return true;
}
void hr_mark(hr_t *r, uint32_t ms, int what)
{
    put(r, pack(ms, (uint32_t)what, 0, HR_MARK), HR_BIG);
    if (what == HR_END) r->most = HR_BIG - HR_HOLES - 1;     // (and through a next talk begun meanwhile)
}
void hr_hole(hr_t *r, uint32_t ms, uintptr_t p, size_t size) { put(r, pack(ms, at4(r, p), (uint32_t)(size >> 2), HR_FREE), HR_BIG); }

int hr_task(hr_t *r, const void *handle, const char *name)
{
    for (int i = 0; i < HR_TASKS; i++) {
        if (r->task[i].h == handle && !strncmp(r->task[i].name, name, sizeof(r->task[i].name) - 1)) return i;   // (an ended task's place in memory is taken again)
        if (r->task[i].h) continue;
        r->task[i].h = handle;
        snprintf(r->task[i].name, sizeof(r->task[i].name), "%s", name);
        return i;
    }
    return -1;
}
static uint32_t *own_of(const hr_t *r, uint32_t at) { return (uint32_t *)&r->own[(at * 2654435761u) >> 22]; }

static void small(hr_t *r, uint32_t ms, uintptr_t p, int32_t bytes)
{
    unsigned w = ms / 100 > W_MAX ? W_MAX : ms / 100, g = (unsigned)((p - r->base) >> 16) & (HR_REGIONS - 1);
    hr_sum_t *c = r->last[g] ? &r->cur[r->half][r->last[g] - 1] : NULL;
    if (!c || (c->w != w && r->cur_n < HR_CUR)) {           // (full: into that region's last one, a little early)
        if (r->cur_n >= HR_CUR) { r->lost_sum++; return; }
        c = &r->cur[r->half][r->cur_n++];
        *c = (hr_sum_t){ .w = (uint16_t)w, .r = (uint8_t)g };
        r->last[g] = (uint8_t)r->cur_n;
    }
    if (bytes > 0) c->a++; else c->f++;
    c->net += bytes;
}
static void lost(hr_t *r, uint32_t ms, unsigned *which)
{
    if (!r->lost_a && !r->lost_f) r->lost_ms = ms;
    ++*which;
}
void hr_alloc(hr_t *r, uint32_t ms, uintptr_t p, size_t size, int task)
{
    uint32_t at = at4(r, p), *o = own_of(r, at);
    *o = at << 5 | (uint32_t)(task + 1);
    memset(r->pc[o - r->own], 0, sizeof(r->pc[0]));
    if (size < HR_BIG_MIN) { small(r, ms, p, (int32_t)size); return; }
    if (!put(r, pack(ms, at, (uint32_t)(size >> 2), HR_ALLOC), r->most)) lost(r, ms, &r->lost_a);
}
void hr_free(hr_t *r, uint32_t ms, uintptr_t p, size_t size)
{
    uint32_t at = at4(r, p), *o = own_of(r, at);
    if (*o >> 5 == at) *o = 0;
    if (size < HR_BIG_MIN) { small(r, ms, p, -(int32_t)size); return; }
    // the same piece taken and freed over and over (a picture's band each frame): kept once, and how often
    uint64_t e = pack(ms, at, (uint32_t)(size >> 2), HR_FREE), took = NO_T(e) - HR_FREE + HR_ALLOC;
    int n = r->n;
    if (n >= 3 && NO_T(r->big[n - 1]) == took) {
        bool more = (r->big[n - 2] & 3) == HR_AGAIN;
        int f = more ? n - 3 : n - 2;                       // the free before this take
        if (f >= 1 && NO_T(r->big[f]) == NO_T(e) && NO_T(r->big[f - 1]) == took) {
            uint32_t k = more ? (uint32_t)(r->big[n - 2] >> 23) & 0x1FFFFF : 0;
            r->big[f + 1] = pack(ms, k + 1, 0, HR_AGAIN);
            r->n = f + 2;
            r->again++;
            return;
        }
    }
    if (!put(r, e, r->most)) lost(r, ms, &r->lost_f);
}

int hr_swap(hr_t *r, int *n)
{
    int h = r->half;
    *n = r->cur_n;
    r->half = !h;
    r->cur_n = 0;
    memset(r->last, 0, sizeof(r->last));
    return h;
}
static void add(hr_t *r, hr_sum_t c)
{
    c.w = (uint16_t)(c.w / r->step * r->step);
    for (int i = r->sum_n - 1; i >= 0 && r->sum[i].w >= c.w; i--)
        if (r->sum[i].w == c.w && r->sum[i].r == c.r) {
            hr_sum_t *o = &r->sum[i];
            unsigned a = o->a + c.a, f = o->f + c.f;
            o->a = (uint16_t)(a > 65535 ? 65535 : a);
            o->f = (uint16_t)(f > 65535 ? 65535 : f);
            o->net += c.net;
            return;
        }
    if (r->sum_n < HR_SUMS) r->sum[r->sum_n++] = c;
    else r->lost_sum += c.a + c.f;
}
static void longer(hr_t *r)                                 // every window twice as long, in place
{
    int n = r->sum_n;
    r->step *= 2;
    r->sum_n = 0;
    for (int i = 0; i < n; i++) { hr_sum_t c = r->sum[i]; add(r, c); }   // (never past i: sum_n <= i)
}
void hr_fold(hr_t *r, int half, int n)
{
    while (r->sum_n + n > HR_SUMS && r->step < 1024) longer(r);
    for (int i = 0; i < n; i++) add(r, r->cur[half][i]);
}

const char *hr_who(const hr_t *r, uintptr_t p)
{
    uint32_t at = at4(r, p), o = *own_of(r, at);
    if (!o || o >> 5 != at) return NULL;
    return (o & 31) ? r->task[(o & 31) - 1].name : "?";
}

static int big_lines(const hr_t *r) { return (r->n + HR_LINE_N - 1) / HR_LINE_N; }
void hr_from_code(hr_t *r, uintptr_t p, const uint32_t *pc)
{
    const uint32_t *o = own_of(r, at4(r, p));
    if (*o >> 5 != at4(r, p)) return;
    uint64_t v = 0;
    for (int i = 0; i < HR_PC; i++) v = v << 21 | (pc[i] - HR_CODE < 1u << 22 ? (pc[i] - HR_CODE) >> 1 : 0);
    r->pc[o - r->own][0] = (uint32_t)(v >> 32);
    r->pc[o - r->own][1] = (uint32_t)v;
}
int hr_code(const hr_t *r, uintptr_t p, char *out, size_t n)
{
    const uint32_t *o = own_of(r, at4(r, p));
    int said = 0;
    if (n) out[0] = 0;
    if (*o >> 5 != at4(r, p)) return 0;
    uint64_t v = (uint64_t)r->pc[o - r->own][0] << 32 | r->pc[o - r->own][1];
    for (int i = HR_PC - 1; i >= 0; i--) {
        unsigned c = (unsigned)(v >> 21 * i) & 0x1FFFFF;
        if (c && n > 9) { snprintf(out, n, " %x", HR_CODE + c * 2); out += 9; n -= 9; said++; }
    }
    return said;
}

int hr_lines(hr_t *r)
{
    int room = (HR_LINES - big_lines(r)) * HR_LINE_N;
    while (r->sum_n > room && r->step < 16384) longer(r);
    if (r->sum_n > room) r->sum_n = room;
    return big_lines(r) + (r->sum_n + HR_LINE_N - 1) / HR_LINE_N;
}
static char *digits(char *p, uint64_t v)                    // 11 of 6 bits, the top first
{
    static const char D[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    for (int s = 60; s >= 0; s -= 6) *p++ = D[(v >> s) & 63];
    return p;
}
void hr_line(const hr_t *r, int i, char *out, size_t n)
{
    int b = big_lines(r);
    bool big = i < b;
    int from = (big ? i : i - b) * HR_LINE_N, all = big ? r->n : r->sum_n;
    int len = snprintf(out, n, "hr %c%d ", big ? 'b' : 's', big ? i : i - b);
    char *p = out + len;
    for (int k = from; k < all && k < from + HR_LINE_N && p + 12 <= out + n; k++) {
        if (big) { p = digits(p, r->big[k]); continue; }
        const hr_sum_t *c = &r->sum[k];                     // w:14, region:7, takes:12, frees:12, net:19 (4 B, signed)
        int32_t net = c->net / 4, most = (1 << 18) - 1;
        net = net > most ? most : net < -most ? -most : net;
        p = digits(p, (uint64_t)c->w << 50 | (uint64_t)c->r << 43 | (uint64_t)(c->a > 4095 ? 4095 : c->a) << 31 |
                      (uint64_t)(c->f > 4095 ? 4095 : c->f) << 19 | ((uint32_t)net & 0x7FFFF));
    }
    *p = 0;
}
