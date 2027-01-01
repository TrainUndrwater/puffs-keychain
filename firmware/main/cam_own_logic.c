#include "cam_own_logic.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#define MUTES_MAGIC 0x314D4143u     // "CAM1"
#define LIST_MAGIC  0x314C4143u     // "CAL1"

static uint32_t sum(const void *p, size_t n)
{
    uint32_t h = 2166136261u;
    for (const uint8_t *b = p; n--; b++) h = (h ^ *b) * 16777619u;
    return h;
}

// ---------------------------------------------------------------- mutes
bool co_key_ok(const char *k)
{
    if (!strcmp(k, CO_PAUSE)) return true;
    return k[0] == 'c' && strlen(k) == 11 && strspn(k + 1, "0123456789abcdef") == 10;
}
static co_mute_t *find(co_mutes_t *c, const char *key)
{
    for (int i = 0; i < CO_KEYS; i++) if (*key && !strcmp(c->m[i].key, key)) return &c->m[i];
    return NULL;
}
static uint32_t now_of(const co_mutes_t *c, uint32_t up) { return (uint32_t)(c->base + up); }
static uint32_t left(const co_mutes_t *c, const co_mute_t *m, uint32_t up)
{
    if (!m->until || m->until == CO_FOREVER) return m->until;
    const uint32_t now = now_of(c, up);
    return m->until > now ? m->until - now : 0;       // (the clock not set yet: one from before the start stays on till it is)
}
static co_mute_t *place(co_mutes_t *c, const char *key, uint32_t up)   // its own, a free one, or that of the oldest that is off
{
    co_mute_t *m = find(c, key);
    for (int i = 0; i < CO_KEYS && !m; i++) if (!*c->m[i].key) m = &c->m[i];
    if (!m) for (int i = 0; i < CO_KEYS; i++) {
        co_mute_t *x = &c->m[i];
        if (strcmp(x->key, CO_PAUSE) && !left(c, x, up) && (!m || x->at < m->at)) m = x;
    }
    if (m && strcmp(m->key, key)) { memset(m, 0, sizeof(*m)); strcpy(m->key, key); }
    return m;
}
// Stamps from a clock that is ahead of ours: how long it lasts is what counts. (until at or under at: done already)
static uint32_t ours(const co_mutes_t *c, uint32_t until, uint32_t at, uint32_t up)
{
    const uint32_t now = now_of(c, up);
    return at > now + CO_JUMP && until > at && until != CO_FOREVER ? now + (until - at) : until;
}
void co_clock(co_mutes_t *c, int64_t epoch, uint32_t up)
{
    const int64_t base = epoch >= CO_CLOCK ? epoch - up : 0, by = base - c->base;
    c->base = base;
    if (by <= CO_JUMP && by >= -CO_JUMP) return;
    for (int i = 0; i < CO_KEYS; i++) {
        co_mute_t *m = &c->m[i];
        if (!*m->key) continue;
        if (!m->up) { if (base) m->until = ours(c, m->until, m->at, up); continue; }   // (from before the start, by a clock that was ahead)
        if (m->until && m->until != CO_FOREVER) m->until = (uint32_t)(m->until + by);
        const uint32_t at = now_of(c, m->up);
        if (!m->told) m->at = base && at <= m->after ? m->after + 1 : at;   // (the Mac knows it by the old one)
        c->dirty = true;
    }
}
bool co_mute(co_mutes_t *c, const char *key, int minutes, uint32_t up)
{
    co_mute_t *m = co_key_ok(key) ? place(c, key, up) : NULL;
    if (!m) return false;
    const uint32_t now = now_of(c, up);
    if (m->at >= CO_CLOCK) m->after = m->at;
    m->at = c->base && now <= m->after ? m->after + 1 : now;     // newer than what it replaces, whatever the clock did
    m->until = !minutes ? 0 : minutes < 0 ? CO_FOREVER : now + minutes * 60u;
    m->up = up;
    m->told = false;
    c->dirty = true;
    return true;
}
uint32_t co_left(const co_mutes_t *c, const char *key, uint32_t up)
{
    const co_mute_t *m = find((co_mutes_t *)c, key);
    return m ? left(c, m, up) : 0;
}
bool co_quiet(const co_mutes_t *c, const char *key, uint32_t up) { return co_left(c, CO_PAUSE, up) || co_left(c, key, up); }

void co_heard_begin(co_mutes_t *c)
{
    for (int i = 0; i < CO_KEYS && c->base; i++) c->m[i].told = false;
}
void co_heard(co_mutes_t *c, const char *key, double until, double at, uint32_t up)
{
    if (!c->base || !co_key_ok(key) || !(at >= 1 && at < UINT32_MAX) || !(until >= 0 && until <= UINT32_MAX)) return;
    const uint32_t a = (uint32_t)at, u = (uint32_t)until;
    co_mute_t *m = place(c, key, up);
    if (!m) return;
    if (a > m->at) {
        m->at = a;
        m->until = ours(c, u, a, up);
        m->up = m->after = 0;
        c->dirty = true;
    }
    m->told = a == m->at && (u == m->until || ours(c, u, a, up) == m->until);   // the same moment, something else: ours stands, and is said
}
bool co_to_tell(const co_mutes_t *c)
{
    for (int i = 0; i < CO_KEYS && c->base; i++) if (*c->m[i].key && c->m[i].at && !c->m[i].told) return true;
    return false;
}
int co_say(const co_mutes_t *c, char *out, size_t n)
{
    size_t k = 0;
    const char *sep = "{";
    for (int i = 0; i < CO_KEYS; i++) {
        const co_mute_t *m = &c->m[i];
        if (!*m->key || !m->at) continue;
        if (k < n) k += snprintf(out + k, n - k, "%s\"%s\":[%lu,%lu]", sep, m->key, (unsigned long)m->until, (unsigned long)m->at);
        sep = ",";
    }
    if (k < n) k += snprintf(out + k, n - k, "%s", *sep == '{' ? "{}" : "}");
    return k < n ? (int)k : 0;
}
void co_mutes_pack(const co_mutes_t *c, co_mutes_file_t *f)
{
    memset(f, 0, sizeof(*f));
    f->magic = MUTES_MAGIC;
    for (int i = 0; i < CO_KEYS; i++) {
        strcpy(f->m[i].key, c->m[i].key);
        f->m[i].until = c->m[i].until;
        f->m[i].at = c->m[i].at;
    }
    f->sum = sum(f->m, sizeof(f->m));
}
bool co_mutes_unpack(co_mutes_t *c, const void *p, size_t n, uint32_t up)
{
    co_mutes_file_t f;
    if (n != sizeof(f)) return false;
    memcpy(&f, p, n);
    if (f.magic != MUTES_MAGIC || f.sum != sum(f.m, sizeof(f.m))) return false;
    for (int i = 0; i < CO_KEYS; i++) {
        f.m[i].key[sizeof(f.m[i].key) - 1] = 0;
        if (!co_key_ok(f.m[i].key) || find(c, f.m[i].key)) continue;
        co_mute_t *m = place(c, f.m[i].key, up);
        if (!m) continue;
        m->until = f.m[i].until;
        m->at = f.m[i].at;
        if (m->at >= CO_CLOCK) { if (c->base) m->until = ours(c, m->until, m->at, up); continue; }
        // made before the clock was set, and Puffs started again since: as if made now, so it lasts a little longer, never less
        if (m->until && m->until != CO_FOREVER) m->until = now_of(c, up) + (m->until > m->at ? m->until - m->at : 0);
        m->at = now_of(c, up);
        m->up = up;
    }
    return true;
}

// ---------------------------------------------------------------- today's events
bool co_same_day(int64_t a, int64_t b)
{
    struct tm x, y;
    const time_t ta = (time_t)a, tb = (time_t)b;
    localtime_r(&ta, &x);
    localtime_r(&tb, &y);
    return x.tm_yday == y.tm_yday && x.tm_year == y.tm_year;
}
static void cut(co_list_t *l, int i)
{
    memmove(&l->ev[i], &l->ev[i + 1], (l->nev - i - 1) * sizeof(l->ev[0]));
    memset(&l->ev[--l->nev], 0, sizeof(l->ev[0]));
}
bool co_put(co_list_t *l, const co_ev_t *e)
{
    if (!*e->id || e->at < CO_CLOCK) return false;
    co_ev_t n;                                                   // (no odd bytes after a text's end: two lists can be compared, and the sum is of all of it)
    memset(&n, 0, sizeof(n));
    snprintf(n.id, sizeof(n.id), "%s", e->id);
    snprintf(n.where, sizeof(n.where), "%s", e->where);
    snprintf(n.line, sizeof(n.line), "%s", e->line);
    n.at = e->at;
    n.pic = e->pic;
    n.from = e->from;
    for (int i = 0; i < l->nev; i++) {
        if (strcmp(l->ev[i].id, n.id)) continue;
        if (n.from < l->ev[i].from || !memcmp(&l->ev[i], &n, sizeof(n))) return false;   // the Mac's own row knows best, then its alert
        cut(l, i);
        break;
    }
    if (l->nev && l->ev[0].at > n.at && !co_same_day(l->ev[0].at, n.at)) return false;   // yesterday's
    while (l->nev && l->ev[l->nev - 1].at < n.at && !co_same_day(l->ev[l->nev - 1].at, n.at)) cut(l, l->nev - 1);
    int at = 0;
    while (at < l->nev && l->ev[at].at >= n.at) at++;
    if (at >= CO_EV) return false;
    if (l->nev == CO_EV) cut(l, CO_EV - 1);
    memmove(&l->ev[at + 1], &l->ev[at], (l->nev - at) * sizeof(n));
    l->ev[at] = n;
    l->nev++;
    return true;
}
bool co_drop(co_list_t *l, const char *id)
{
    for (int i = 0; i < l->nev; i++) if (!strcmp(l->ev[i].id, id) && l->ev[i].from == CO_OWN) { cut(l, i); return true; }
    return false;
}
void co_mac_begin(co_list_t *l)
{
    for (int i = l->nev - 1; i >= 0; i--) if (l->ev[i].from != CO_OWN) cut(l, i);
}
void co_merge(co_list_t *l, const co_list_t *kept)
{
    for (int i = 0; i < kept->nev; i++) {
        bool have = false;
        for (int k = 0; k < l->nev; k++) have |= !strcmp(l->ev[k].id, kept->ev[i].id);
        if (!have) co_put(l, &kept->ev[i]);
    }
    if (l->ncam) return;                                         // the Mac has answered since the start
    memcpy(l->cam, kept->cam, sizeof(l->cam));
    memcpy(l->set, kept->set, sizeof(l->set));
    l->ncam = kept->ncam;
    l->family = kept->family;
    l->family_at = kept->family_at;
}
void co_today(co_list_t *out, const co_list_t *l, int64_t now)
{
    *out = *l;
    for (int i = out->nev - 1; i >= 0; i--) if (!co_same_day(out->ev[i].at, now)) cut(out, i);
    if (!co_same_day(out->family_at, now)) out->family = 0;
}
void co_list_pack(co_list_file_t *f, const co_list_t *l)
{
    memset(f, 0, sizeof(*f));
    f->magic = LIST_MAGIC;
    memcpy(&f->l, l, sizeof(*l));
    f->sum = sum(&f->l, sizeof(f->l));
}
bool co_list_unpack(co_list_t *l, const void *p, size_t n)
{
    const co_list_file_t *f = p;
    if (n != sizeof(*f) || f->magic != LIST_MAGIC || f->sum != sum(&f->l, sizeof(f->l))) return false;
    if (f->l.nev < 0 || f->l.nev > CO_EV || f->l.ncam < 0 || f->l.ncam > CO_CAMS) return false;
    *l = f->l;
    return true;
}

// ---------------------------------------------------------------- the picture
void co_thumb(const uint16_t *s, int px, uint16_t *out, int side)
{
    enum { R = 14 };
    const uint16_t card = (0x24 >> 3) << 11 | (0x24 >> 2) << 5 | 0x28 >> 3;
    for (int y = 0; y < side; y++) for (int x = 0; x < side; x++) {
        const int dx = x < R ? R - x : x >= side - R ? x - (side - R) + 1 : 0, dy = y < R ? R - y : y >= side - R ? y - (side - R) + 1 : 0;
        if (dx && dy && (2 * dx - 1) * (2 * dx - 1) + (2 * dy - 1) * (2 * dy - 1) > 4 * R * R) { out[y * side + x] = card; continue; }
        const int x0 = x * px / side, x1 = (x + 1) * px / side, y0 = y * px / side, y1 = (y + 1) * px / side, n = (x1 - x0) * (y1 - y0);
        int r = 0, g = 0, b = 0;
        for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) { const uint16_t p = s[j * px + i]; r += p >> 11; g += p >> 5 & 63; b += p & 31; }
        out[y * side + x] = (uint16_t)((r + n / 2) / n << 11 | (g + n / 2) / n << 5 | (b + n / 2) / n);
    }
}
