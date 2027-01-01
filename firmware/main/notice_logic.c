#include "notice_logic.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>

static const char *const DAY[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };

int32_t nt_day(int64_t at)
{
    time_t x = (time_t)at;
    struct tm t;
    localtime_r(&x, &t);
    int y = t.tm_year + 1900, m = t.tm_mon + 1;               // (days since 1970, from the date alone: no clock change in it)
    y -= m <= 2;
    const int era = y / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + t.tm_mday - 1;
    return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}
static int weekday(int32_t day) { return (int)((day + 4) % 7); }   // 1 January 1970 was a Thursday
static int64_t midnight(int64_t at, int plus)
{
    time_t x = (time_t)at;
    struct tm t;
    localtime_r(&x, &t);
    t.tm_hour = t.tm_min = t.tm_sec = 0;
    t.tm_mday += plus;
    t.tm_isdst = -1;
    return (int64_t)mktime(&t);
}
void nt_range(int64_t now, int64_t *from, int64_t *to)
{
    *from = midnight(now, -NT_DAYS);
    *to = midnight(now, NT_DAYS + 2);
}
void nt_start(nt_days_t *d, int64_t now)
{
    memset(d, 0, sizeof(*d));
    d->today = nt_day(now);
}
static uint32_t key(const char *s)                            // the same title: case and spaces apart
{
    uint32_t h = 2166136261u;
    bool gap = false, any = false;
    for (; *s; s++) {
        if (isspace((unsigned char)*s)) { gap = any; continue; }
        if (gap) h = (h ^ ' ') * 16777619u;
        gap = false;
        any = true;
        h = (h ^ (uint32_t)tolower((unsigned char)*s)) * 16777619u;
    }
    return any ? h ? h : 1 : 0;
}
static nt_run_t *run(nt_days_t *d, uint32_t k)
{
    for (int i = 0; i < d->runs_n; i++) if (d->runs[i].key == k) return &d->runs[i];
    if (d->runs_n >= NT_RUNS) { d->full = true; return NULL; }
    d->runs[d->runs_n] = (nt_run_t){ .key = k };
    return &d->runs[d->runs_n++];
}
#define UNSURE (1u << 31)
_Static_assert(NT_SPAN < 31, "a bit a day, and one to spare");
void nt_unsure(nt_days_t *d, const char *title)
{
    const uint32_t k = key(title);
    nt_run_t *r = k ? run(d, k) : NULL;
    if (r) r->on |= UNSURE;
}
void nt_add(nt_days_t *d, const char *title, const char *where, int64_t start, int64_t end, bool allday)
{
    const uint32_t k = key(title);
    if (!k || !start) return;
    if (end < start) end = start;
    const int32_t a = nt_day(start), b = end > start ? nt_day(end - 1) : a, i = a - (d->today - NT_DAYS);
    if (i >= 0 && i < NT_SPAN) {
        nt_run_t *r = run(d, k);
        if (r) r->on |= 1u << i;
    }
    if (b < d->today || a > d->today + 1) return;
    for (int j = 0; j < d->near_n; j++) {
        nt_near_t *e = &d->near[j];
        if (e->key != k || e->start != start || e->end != end) continue;
        e->seen = true;
        if (!e->area[0]) nt_area(e->area, sizeof(e->area), where);      // the same one in a second calendar
        return;
    }
    if (d->near_n >= NT_NEAR) { d->full = true; return; }
    int j = d->near_n++;
    while (j > 0 && d->near[j - 1].start > start) { d->near[j] = d->near[j - 1]; j--; }
    nt_near_t *e = &d->near[j];
    *e = (nt_near_t){ .start = start, .end = end, .key = k, .allday = allday, .seen = true };
    size_t w = 0;                                             // single spaces, whole letters
    for (const char *s = title; *s && w < sizeof(e->title) - 1; s++) {
        if (!isspace((unsigned char)*s)) e->title[w++] = *s == '"' ? '\'' : *s;
        else if (w && e->title[w - 1] != ' ') e->title[w++] = ' ';
        if (w == sizeof(e->title) - 1 && s[1]) while (w && ((unsigned char)s[1] & 0xC0) == 0x80) { s--; w--; }
    }
    while (w && e->title[w - 1] == ' ') w--;
    e->title[w] = 0;
    nt_area(e->area, sizeof(e->area), where);
}

void nt_look(nt_days_t *d) { for (int i = 0; i < d->near_n; i++) d->near[i].seen = false; }
void nt_looked(nt_days_t *d, int64_t from, int64_t to)
{
    int n = 0;
    for (int i = 0; i < d->near_n; i++) {
        const nt_near_t *e = &d->near[i];
        if (e->seen || e->start >= to || (e->end > e->start ? e->end <= from : e->start < from)) d->near[n++] = *e;
    }
    d->near_n = n;
}

// ---- only the ZIP code (31 Dec: a town's name can't be told from a person's or a house's before or after a comma, so none is ever passed on)
void nt_area(char *out, size_t n, const char *where)
{
    out[0] = 0;
    char s[304];
    size_t k = 0;
    for (const char *p = where ? where : ""; *p && k < sizeof(s) - 3; p++) {      // its lines: commas between
        if (*p == '\n' || *p == '\r') { if (k && s[k - 1] != ' ') { s[k++] = ','; s[k++] = ' '; } }
        else if (*p != ' ' || (k && s[k - 1] != ' ')) s[k++] = *p;
    }
    s[k] = 0;
    for (const char *c = s; (c = strstr(c, ", ")); c += 2) {                       // ", XY 00000": the last one
        const char *z = c + 5;
        if (!isupper((unsigned char)c[2]) || !isupper((unsigned char)c[3]) || c[4] != ' ') continue;
        if (strspn(z, "0123456789") == 5 && !isalpha((unsigned char)z[5])) snprintf(out, n, "%.5s", z);
    }
}

// ---- the facts
static uint32_t in_a_row(uint32_t on, int i, int step, int32_t first, int *n)   // the weekdays right beside, none missing; a weekend day only if it has it too
{
    uint32_t got = 0;
    *n = 0;
    for (int k = 0; k < NT_DAYS; k++) {
        i += step;
        if (i < 0 || i >= NT_SPAN) break;
        if (on & 1u << i) { got |= 1u << i; ++*n; }
        else { const int w = weekday(first + i); if (w && w != 6) break; }
    }
    return got;
}
int nt_facts(const nt_days_t *d, int64_t now, nt_fact_t *f, int most)
{
    int n = 0;
    if (!d->at || nt_day(now) != d->today) return 0;
    const int32_t first = d->today - NT_DAYS;
    for (int t = 0; t < 2; t++) {
        const int32_t day = d->today + t;
        const int at = NT_DAYS + t;
        int timed[NT_NEAR], timed_n = 0;
        for (int i = 0; i < d->near_n && i < NT_NEAR; i++) {
            const nt_near_t *e = &d->near[i];
            const int32_t a = nt_day(e->start), b = e->end > e->start ? nt_day(e->end - 1) : a;
            bool told = false;
            if (day < a || day > b) continue;
            for (int j = 0; j < i; j++) {
                const nt_near_t *o = &d->near[j];
                told = told || (o->key == e->key && nt_day(o->start) <= day && day <= (o->end > o->start ? nt_day(o->end - 1) : nt_day(o->start)));
            }
            if (told) continue;
            if (b > a && (e->allday || e->end - e->start >= 86400)) {              // one entry over several days
                if ((day == a || day == b) && n < most) f[n++] = (nt_fact_t){ .kind = day == b ? NT_LAST_OF : NT_FIRST_OF, .tomorrow = t, .a = i, .n = b - a + 1 };
                continue;
            }
            if (!e->allday) timed[timed_n++] = i;
            uint32_t on = 0;
            for (int j = 0; j < d->runs_n && j < NT_RUNS; j++) if (d->runs[j].key == e->key) on = d->runs[j].on;
            if (d->full || on & UNSURE || !(on & 1u << at)) continue;
            const uint32_t before = on & ((1u << at) - 1), later = on & ~((2u << at) - 1);
            int row = 0;
            uint32_t days = in_a_row(before, at, -1, first, &row);
            if (row >= NT_RUN && !later) { if (n < most) f[n++] = (nt_fact_t){ .kind = NT_LAST, .tomorrow = t, .a = i, .row = days, .n = row }; continue; }
            if (before) continue;
            days = in_a_row(later, at, 1, first, &row);
            if (row >= NT_RUN && n < most) f[n++] = (nt_fact_t){ .kind = NT_FIRST, .tomorrow = t, .a = i, .row = days, .n = row };
        }
        for (int i = 0; i < timed_n; i++)
            for (int j = i + 1; j < timed_n; j++)
                if (d->near[timed[j]].start < d->near[timed[i]].end && d->near[timed[i]].start < d->near[timed[j]].end && n < most)
                    f[n++] = (nt_fact_t){ .kind = NT_CLASH, .tomorrow = t, .a = timed[i], .b = timed[j] };
    }
    return n;
}
int nt_words(const nt_days_t *d, int64_t now, char *out, size_t n)
{
    nt_fact_t f[NT_FACTS];
    const int k = nt_facts(d, now, f, NT_FACTS);
    int said = 0;
    size_t at = 0;
    if (n) out[0] = 0;
    for (int i = 0; i < k; i++) {
        char one[420], days[120] = "";
        const char *a = d->near[f[i].a].title, *word = f[i].tomorrow ? "tomorrow" : "today";
        if (f[i].kind == NT_LAST) {
            if (f[i].n > 5) snprintf(days, sizeof(days), "the %d days before", f[i].n);
            else for (int b = 0, m = 0; b < NT_SPAN; b++) {
                if (!(f[i].row & 1u << b)) continue;
                m++;
                snprintf(days + strlen(days), sizeof(days) - strlen(days), "%s%s", m == 1 ? "" : m == f[i].n ? " and " : ", ", DAY[weekday(d->today - NT_DAYS + b)]);
            }
            snprintf(one, sizeof(one), " \"%s\": %s is the last one. It was also on %s, and the calendar has none in the next %d days.", a, word, days, NT_DAYS);
        } else if (f[i].kind == NT_FIRST) snprintf(one, sizeof(one), " \"%s\": %s is the first one, with more on the days after.", a, word);
        else if (f[i].kind == NT_CLASH) snprintf(one, sizeof(one), " \"%s\" and \"%s\" overlap %s.", a, d->near[f[i].b].title, word);
        else snprintf(one, sizeof(one), " \"%s\": %s is the %s of its %d days.", a, word, f[i].kind == NT_LAST_OF ? "last" : "first", f[i].n);
        if (at + strlen(one) + (said ? 0 : strlen(NT_HEAD)) >= n) break;                     // whole ones only
        at += (size_t)snprintf(out + at, n - at, "%s%s", said ? "" : NT_HEAD, one);
        said++;
    }
    return said;
}

// ---- something to go out after
static const char *const WHO[] = {
#define PLAN_WHO(k, w) [NT_##k] = w,
#define PLAN(k, w)
#define PLAN_KIDS_ONLY(w)
#include "../../companion/plan_kinds.inc"
#undef PLAN_WHO
#undef PLAN
};
static const struct { uint8_t plan; const char *w; } ROW[] = {
#define PLAN_WHO(k, w)
#define PLAN(k, w) { NT_##k, w },
#include "../../companion/plan_kinds.inc"
#undef PLAN
#undef PLAN_KIDS_ONLY
};
static const char *const KIDS_ONLY[] = {
#define PLAN(k, w)
#define PLAN_KIDS_ONLY(w) w,
#include "../../companion/plan_kinds.inc"
#undef PLAN_WHO
#undef PLAN
#undef PLAN_KIDS_ONLY
};
static bool is_word(const char *w, const char *row, size_t n)        // it, its plural, or what it starts with ("chemo*")
{
    if (row[n - 1] == '*') return !strncmp(w, row, n - 1);
    return !strncmp(w, row, n) && (!w[n] || (w[n] == 's' && !w[n + 1]));
}
static bool has_row(const char *last, const char *w, const char *row)
{
    const size_t a = strcspn(row, " ");
    return row[a] ? is_word(last, row, a) && is_word(w, row + a + 1, strlen(row + a + 1)) : is_word(w, row, a);
}
static size_t next_word(const char **p, char w[24])                  // small letters; "kid's" is "kids"
{
    size_t n = 0;
    const char *s = *p;
    while (*s) {
        const size_t quote = *s == '\'' ? 1 : !strncmp(s, "\xE2\x80\x99", 3) ? 3 : 0;
        const unsigned char c = (unsigned char)*s;
        if (quote) { s += quote; continue; }
        if (c < 0x80 && isalnum(c)) { if (n < 23) w[n++] = (char)tolower(c); }
        else if (n) break;
        s++;
    }
    w[n] = 0;
    *p = s;
    return n;
}
nt_plan_t nt_plan(const char *title)
{
    char last[24] = "", w[24];
    size_t best = sizeof(ROW) / sizeof(ROW[0]);
    while (next_word(&title, w)) {
        for (size_t i = 0; i < best; i++) if (has_row(last, w, ROW[i].w)) best = i;   // the first row wins, wherever it is said
        memcpy(last, w, sizeof(last));
    }
    const nt_plan_t p = best < sizeof(ROW) / sizeof(ROW[0]) ? (nt_plan_t)ROW[best].plan : NT_UNCLEAR;
    return PLAN_NEW_WORDS || p == NT_NEVER ? p : p == NT_UNCLEAR ? NT_KIDS : p == NT_KIDS ? p : NT_COUPLE;   // (held: children, or the others alike)
}
const char *nt_plan_who(nt_plan_t p) { return !PLAN_NEW_WORDS && p != NT_KIDS ? "" : p < NT_NEVER ? WHO[p] : WHO[NT_UNCLEAR]; }
bool nt_plan_fits(const char *reason, nt_plan_t p)
{
    char last[24] = "", w[24];
    if (p == NT_KIDS) return true;
    while (next_word(&reason, w)) {
        for (size_t i = 0; i < sizeof(KIDS_ONLY) / sizeof(KIDS_ONLY[0]); i++) if (has_row(last, w, KIDS_ONLY[i])) return false;
        memcpy(last, w, sizeof(last));
    }
    return true;
}
bool nt_out(const nt_days_t *d, int64_t now, nt_out_t *o)
{
    nt_fact_t f[NT_FACTS];
    const int k = nt_facts(d, now, f, NT_FACTS);
    for (int i = 0; i < k; i++) {
        const nt_near_t *e = &d->near[f[i].a];
        const nt_plan_t plan = nt_plan(e->title);
        if (f[i].kind == NT_CLASH || plan == NT_NEVER) continue;
        *o = (nt_out_t){ .day = d->today + f[i].tomorrow, .tomorrow = f[i].tomorrow, .plan = plan };
        if (e->allday || e->end - e->start >= 86400) strcpy(o->from, "16:00");
        else {
            time_t x = (time_t)e->end;
            struct tm t;
            localtime_r(&x, &t);
            strftime(o->from, sizeof(o->from), "%H:%M", &t);
            if (nt_day(e->end) > o->day || strcmp(o->from, "21:30") >= 0) continue;        // over too late to go anywhere
        }
        strcpy(o->area, e->area);
        o->id = (((e->key ^ (uint32_t)o->day) * 16777619u) ^ (uint32_t)((o->from[0] << 24) | (o->from[1] << 16) | (o->from[3] << 8) | o->from[4])) * 16777619u;
        if (plan != NT_KIDS) o->id = (o->id ^ (uint32_t)plan) * 16777619u;   // (one kept from before the kinds was looked up for children)
        return true;
    }
    return false;
}
bool nt_due(const nt_days_t *d, int64_t now, bool changed)
{
    return changed || !d->at || nt_day(now) != d->today || now - d->at >= NT_OLD_S || now < d->at;
}
