// month_logic.c: see month_logic.h
#include "month_logic.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#define MAGIC(f) (0x484E4F4Du ^ (uint32_t)sizeof(f))
#define MOST  1000000000

int32_t mo_month(int64_t now)
{
    if (now < MO_CLOCK) return 0;
    time_t x = (time_t)now;
    struct tm t;
    localtime_r(&x, &t);
    return t.tm_year * 12 + t.tm_mon;
}
static void roll(mo_t *t, int32_t month)
{
    if (!month) return;
    if (t->k.month != month) { t->k.month = month; t->k.usd = t->k.mac = t->k.base = 0; t->dirty = true; }
    if (t->k.loose) { t->k.usd += t->k.loose; t->k.loose = 0; t->dirty = true; }
}
bool mo_ok(mo_t *t, int32_t month, int need)
{
    roll(t, month);
    return !month || (int64_t)t->k.usd + t->k.mac + need <= MO_CAP;
}
void mo_spend(mo_t *t, int32_t month, int usd)
{
    roll(t, month);
    if (usd <= 0) return;
    int32_t *to = month ? &t->k.usd : &t->k.loose;
    *to = *to > MOST - usd ? MOST : *to + usd;
    t->dirty = true;
}
static int32_t cost(int64_t ms) { return ms <= 0 ? 0 : ms > 7200000 ? 6000000 : (int32_t)(ms * 5 / 6); }   // $0.05 a minute
typedef struct { int64_t plain, cached, wrote, out; } tok_t;
static const tok_t LUNA = { 100, 10, 125, 500 }, SOL = { 2000, 100, 2500, 10000 };   // $0.10, 0.01, 0.125 and 0.50 a million; $2, 0.10, 2.50 and 10
static int price(const tok_t *at, const tok_t *k)
{
    const int64_t usd = ((k->plain > 0 ? k->plain : 0) * at->plain + k->cached * at->cached + k->wrote * at->wrote + k->out * at->out + 999) / 1000;
    return usd < 0 || usd > MO_CAP ? MO_CAP : (int)usd;
}
int mo_ask_guess(int in, int out) { return price(&LUNA, &(tok_t){ .plain = in, .out = out }); }
static int64_t field(const char *b, const char *e, const char *k)   // "k": 12 in b..e; 0: not there
{
    const size_t n = strlen(k);
    for (const char *p = b; p + n < e; p++) {
        if (memcmp(p, k, n)) continue;
        int64_t v = 0;
        for (p += n; p < e && (*p == ' ' || *p == ':' || *p == '\n'); p++) {}
        for (; p < e && *p >= '0' && *p <= '9' && v < 100000000; p++) v = v * 10 + *p - '0';
        return v;
    }
    return 0;
}
// no tree of it: up to 72 KB, maybe in a talk. The "usage" that many objects deep alone, never one inside a tool or its words
static bool usage(const char *s, size_t n, int level, tok_t *k)
{
    static const char KEY[] = "\"usage\"";
    const char *own = NULL;
    int deep = 0;
    bool in = false;
    for (size_t i = 0; i < n; i++) {
        const char c = s[i];
        if (in) {
            if (c == '\\') i++;
            else if (c == '"') in = false;
        } else if (c == '"') {
            if (deep == level && n - i > sizeof(KEY) && !memcmp(s + i, KEY, sizeof(KEY) - 1)) own = s + i;
            in = true;
        } else if (c == '{' || c == '[') deep++;
        else if ((c == '}' || c == ']') && --deep == level && own) {
            const char *e = s + i;
            const int64_t all = field(own, e, "\"input_tokens\""), cached = field(own, e, "\"cached_tokens\""), wrote = field(own, e, "\"cache_write_tokens\"");
            *k = (tok_t){ all - cached - wrote, cached, wrote, field(own, e, "\"output_tokens\"") };
            return all != 0;
        } else if (c == ',' && deep == level) own = NULL;   // "usage": null
    }
    return false;
}
int mo_usage(const char *s, size_t n) { tok_t k; return usage(s, n, 1, &k) ? price(&LUNA, &k) : -1; }
int mo_talk_event(const char *s, size_t n, bool *search)   // {"type": "response.event", "event": {"type": ..., "response": {...}}}, ending in 0
{
    tok_t k;
    *search = false;
    if (!strstr(s, "\"response.event\"")) return 0;        // (a quote inside words has a backslash before it: these are names only)
    if (strstr(s, "\"response.output_item.done\"")) { *search = strstr(s, "\"web_search_call\"") != NULL; return *search ? MO_WEB : 0; }
    if (!strstr(s, "\"response.completed\"") && !strstr(s, "\"response.incomplete\"") && !strstr(s, "\"response.failed\"")) return 0;
    if (!usage(s, n, 3, &k)) k = (tok_t){ .plain = MO_IN_LOOK, .out = MO_OUT_LOOK };
    return price(&SOL, &k);
}
bool mo_talk_full(mo_t *t, int32_t month, int64_t ms)
{
    if (!t->on || t->carry) return false;   // (a carried one: the Mac may be counting it)
    const int32_t more = cost(ms - t->began) - MO_START;
    return !mo_ok(t, month, more > 0 ? more : 0);
}
static void settle(mo_t *t, int32_t month, int checks)
{
    if (t->wait && checks == t->wait_checks) mo_spend(t, month, t->wait_usd);
    t->wait = false;
}
void mo_begin(mo_t *t, int32_t month, int64_t ms)
{
    t->on = true;
    t->carry = false;
    t->began = ms;
    mo_spend(t, month, MO_START);
}
void mo_carry(mo_t *t, int32_t month, int64_t ms, int checks)
{
    settle(t, month, checks);
    t->on = t->carry = true;
    t->began = ms;
    t->checks = checks;
}
void mo_end(mo_t *t, int32_t month, int64_t ms, int checks)
{
    if (!t->on) return;
    t->on = false;
    const int32_t usd = cost(ms - t->began);
    if (!t->carry) { mo_spend(t, month, usd - MO_START); return; }   // over midnight on the 1st: the rest is the new month's
    t->wait = checks == t->checks;       // else the Mac answered meanwhile: it follows the talk to its end
    t->wait_at = ms;
    t->wait_usd = usd;
    t->wait_checks = t->checks;
}
void mo_tick(mo_t *t, int32_t month, int64_t ms, int checks)
{
    roll(t, month);
    if (t->wait && (checks != t->wait_checks || ms - t->wait_at >= MO_CARRY_MS)) settle(t, month, checks);
}
static uint32_t sum(const void *k, size_t n)
{
    uint32_t h = 2166136261u;
    for (const uint8_t *p = k; n--; p++) h = (h ^ *p) * 16777619u;
    return h;
}
void mo_pack(mo_file_t *f, const mo_kept_t *k) { *f = (mo_file_t){ .magic = MAGIC(*f), .sum = sum(k, sizeof(*k)), .k = *k }; }
bool mo_unpack(mo_kept_t *k, const void *b, size_t n)
{
    mo_kept_t x = { 0 };
    if (n == sizeof(mo_file_t)) {
        mo_file_t f;
        memcpy(&f, b, n);
        if (f.magic != MAGIC(f) || f.sum != sum(&f.k, sizeof(f.k))) return false;
        x = f.k;
    } else if (n == sizeof(mo_file1_t)) {
        mo_file1_t f;
        memcpy(&f, b, n);
        if (f.magic != MAGIC(f) || f.sum != sum(&f.k, sizeof(f.k))) return false;
        x = (mo_kept_t){ .month = f.k.month, .usd = f.k.usd, .loose = f.k.loose, .joined = 1 };
    } else return false;
    if (x.usd < 0 || x.loose < 0 || x.mac < 0) return false;
    if (x.joined) x.base = x.usd;
    x.joined = 0;
    *k = x;
    return true;
}
static int ym_of(int32_t month) { return (1900 + month / 12) * 100 + month % 12 + 1; }
void mo_saved(mo_t *t, const mo_kept_t *k) { if (k->joined) t->sure = true; }
void mo_say(mo_t *t, int32_t month, char *out, size_t n)
{
    roll(t, month);
    if (!month || !t->sure) snprintf(out, n, "0.0");
    else snprintf(out, n, "%d.%d", ym_of(month), (int)t->k.usd);
}
bool mo_heard(mo_t *t, int32_t month, int ym, int mac, int puffs)
{
    roll(t, month);
    if (!month || ym != ym_of(month) || mac < 0 || puffs < 0 || mac > MOST || puffs > MOST) return false;
    if (mac > t->k.mac) { t->k.mac = mac; t->news = true; }
    if (!t->k.joined) {
        const int32_t lost = puffs - t->k.base;
        if (lost > 0) mo_spend(t, month, lost);
        t->k.joined = 1;
        t->dirty = true;
    }
    return true;
}
