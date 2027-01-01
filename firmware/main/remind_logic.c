// remind_logic.h: no hardware (tests/host/test_reminders.py)
#include "remind_logic.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "cam_alert_logic.h"

// ---------------------------------------------------------------- days and the clock
static int64_t days_of(int y, int m, int d)   // since 1 Jan 1970
{
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    return (int64_t)era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}
static void day_to(int64_t z, rl_wall_t *w)
{
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int doe = (int)(z - era * 146097), yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    w->d = (int8_t)(doy - (153 * mp + 2) / 5 + 1);
    w->mo = (int8_t)(mp + (mp < 10 ? 3 : -9));
    w->y = (int16_t)(yoe + era * 400 + (w->mo <= 2));
}
static int month_len(int y, int m) { return (int)(days_of(m == 12 ? y + 1 : y, m == 12 ? 1 : m + 1, 1) - days_of(y, m, 1)); }
static int64_t flat(rl_wall_t w) { return days_of(w.y, w.mo, w.d) * 86400 + w.h * 3600 + w.mi * 60; }
rl_wall_t rl_wall(int64_t at)
{
    const time_t t = (time_t)at;
    struct tm m;
    localtime_r(&t, &m);
    return (rl_wall_t){ (int16_t)(m.tm_year + 1900), (int8_t)(m.tm_mon + 1), (int8_t)m.tm_mday, (int8_t)m.tm_hour, (int8_t)m.tm_min };
}
static int64_t offset(int64_t at)   // local less UTC, s
{
    const time_t t = (time_t)at;
    struct tm m;
    localtime_r(&t, &m);
    return days_of(m.tm_year + 1900, m.tm_mon + 1, m.tm_mday) * 86400 + m.tm_hour * 3600 + m.tm_min * 60 + m.tm_sec - at;
}
int64_t rl_epoch(rl_wall_t w)
{
    const int64_t u = flat(w), a = u - offset(u - 86400), b = u - offset(u + 86400);   // by the clock before a change, and after it
    const bool a_ok = a + offset(a) == u, b_ok = b + offset(b) == u;
    if (a_ok && b_ok) return a < b ? a : b;
    return b_ok ? b : a;
}
static bool wall_ok(rl_wall_t w)
{
    return w.y >= 2025 && w.y < 2100 && w.mo >= 1 && w.mo <= 12 && w.d >= 1 && w.d <= month_len(w.y, w.mo) && w.h >= 0 && w.h < 24 && w.mi >= 0 && w.mi < 60;
}
bool rl_timer(const rl_item_t *it) { return it->kind == 'T' && !it->wall.y; }
bool rl_quiet(int64_t at) { const rl_wall_t w = rl_wall(at); return cam_quiet_hours(at > RL_CLOCK_OK, w.h, w.mi); }

static void put(char *out, size_t n, const char *s)
{
    const size_t k = strlen(out);
    if (k < n) snprintf(out + k, n - k, "%s", s);
}
static const char *const DAY[] = { "sunday", "monday", "tuesday", "wednesday", "thursday", "friday", "saturday" };
static const char *const MONTH[] = { "january", "february", "march", "april", "may", "june", "july", "august", "september", "october", "november", "december" };
void rl_say_time(char *out, size_t n, int64_t at, int64_t now)
{
    const rl_wall_t w = rl_wall(at), t = rl_wall(now);
    const int64_t day = days_of(w.y, w.mo, w.d), off = day - days_of(t.y, t.mo, t.d);
    char b[32];
    snprintf(out, n, "%d:%02d %s", (w.h + 11) % 12 + 1, w.mi, w.h < 12 ? "AM" : "PM");
    if (off == 0 || off == 1) { put(out, n, off ? " tomorrow" : " today"); return; }
    const char *wd = DAY[(day + 4) % 7], *mo = MONTH[w.mo - 1];
    snprintf(b, sizeof(b), " on %c%s, %c%s %d", wd[0] - 32, wd + 1, mo[0] - 32, mo + 1, w.d);
    put(out, n, b);
    if (w.y != t.y) { snprintf(b, sizeof(b), ", %d", w.y); put(out, n, b); }
}
void rl_say_left(char *out, size_t n, int64_t s)
{
    static const struct { int s; const char *name; } U[] = { { 86400, "day" }, { 3600, "hour" }, { 60, "minute" }, { 1, "second" } };
    int said = 0;
    *out = 0;
    if (s >= 600) s = (s + 30) / 60 * 60;             // no seconds of a long one
    for (int i = 0; i < 4 && said < 2; i++) {
        const int64_t v = s / U[i].s;
        s %= U[i].s;
        if (!v) { if (said) break; continue; }
        char b[32];
        snprintf(b, sizeof(b), "%s%d %s%s", said ? " " : "", (int)v, U[i].name, v == 1 ? "" : "s");
        put(out, n, b);
        said++;
    }
    if (!said) put(out, n, "no time");
}

// ---------------------------------------------------------------- the words of a time
#define TOKS 72
typedef struct { uint16_t a, b; char w[14]; } tok_t;
typedef struct { tok_t t[TOKS]; int n; } toks_t;
static bool is_word(unsigned char c) { return isalpha(c) || c == '\'' || c >= 0x80; }
static void split(const char *s, toks_t *o)   // words, numbers, and : - / . between two numbers; "5pm" is two, "p.m." one
{
    o->n = 0;
    for (size_t i = 0; s[i] && o->n < TOKS;) {
        const unsigned char c = (unsigned char)s[i];
        size_t e = i;
        const bool among = i && isdigit((unsigned char)s[i - 1]) && isdigit((unsigned char)s[i + 1]);
        if (isdigit(c)) while (isdigit((unsigned char)s[e])) e++;
        else if (is_word(c)) {
            while (is_word((unsigned char)s[e])) e++;
            if (e == i + 1 && strchr("aApP", c) && s[e] == '.' && tolower((unsigned char)s[e + 1]) == 'm' && !is_word((unsigned char)s[e + 2])) e += s[e + 2] == '.' ? 3 : 2;
        } else if (strchr(":-/.", c) && among) e++;
        else { i++; continue; }
        tok_t *t = &o->t[o->n++];
        size_t k = 0;
        for (size_t j = i; j < e; j++) if (k + 1 < sizeof(t->w) && !(s[j] == '.' && e > i + 1) && s[j] != '\'') t->w[k++] = (char)tolower((unsigned char)s[j]);
        t->w[k] = 0;
        t->a = (uint16_t)i;
        t->b = (uint16_t)e;
        i = e;
    }
}
static const char *tk(const toks_t *t, int i) { return i >= 0 && i < t->n ? t->t[i].w : ""; }
static bool is(const toks_t *t, int i, const char *w) { return !strcmp(tk(t, i), w); }
static bool in(const char *w, const char *const *l) { for (; *l; l++) if (!strcmp(w, *l)) return true; return false; }
static int num(const toks_t *t, int i, int *v)   // tokens taken
{
    static const char *const N[] = { "zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten", "eleven", "twelve", "thirteen",
                                     "fourteen", "fifteen", "sixteen", "seventeen", "eighteen", "nineteen" };
    static const char *const TENS[] = { "twenty", "thirty", "forty", "fifty", "sixty", "ninety" };
    static const int TEN[] = { 20, 30, 40, 50, 60, 90 };
    const char *w = tk(t, i);
    if (isdigit((unsigned char)*w)) { *v = strlen(w) > 5 ? 99999 : atoi(w); return 1; }
    for (int k = 0; k < 20; k++) if (!strcmp(w, N[k])) { *v = k; return 1; }
    for (int k = 0; k < 6; k++)
        if (!strcmp(w, TENS[k])) {
            *v = TEN[k];
            for (int u = 1; u < 10; u++) if (is(t, i + 1, N[u])) { *v += u; return 2; }
            return 1;
        }
    return 0;
}

typedef struct {
    int64_t secs;                      // so long from now
    int days, months;                  // ... or so many days, months on
    bool dur, timed, today, given, year;   // given: a day of its own, w; year: that one and no other
    int wday;                          // 1 Sunday .. 7, 0: none
    rl_wall_t w;                       // the date
    int h, mi, mer;                    // mer: 0 not said, 1 AM, 2 PM, 3 the hour as it is, 4 at night
    bool bad;
} say_t;

static int unit(const char *w, int *mo)   // seconds; days as 86400; months in *mo
{
    static const struct { const char *w; int s; } U[] = { { "second", 1 }, { "sec", 1 }, { "minute", 60 }, { "min", 60 }, { "hour", 3600 }, { "hr", 3600 }, { "day", 86400 }, { "week", 604800 } };
    char b[14];
    snprintf(b, sizeof(b), "%s", w);
    const size_t k = strlen(b);
    if (k > 2 && b[k - 1] == 's') b[k - 1] = 0;
    for (size_t i = 0; i < sizeof(U) / sizeof(U[0]); i++) if (!strcmp(b, U[i].w)) return U[i].s;
    *mo = !strcmp(b, "month") ? 1 : !strcmp(b, "year") ? 12 : 0;
    return 0;
}
static int dur(const toks_t *t, int i, say_t *a)   // "20 minutes", "half an hour", "an hour and a half", "1 hour 5 minutes"
{
    const int from = i;
    for (;;) {
        int j = i, v = 0, k, mo = 0, part = 0;          // part: tenths more
        if (j > from && is(t, j, "and")) j++;
        if (is(t, j, "half") && (is(t, j + 1, "an") || is(t, j + 1, "a")) && unit(tk(t, j + 2), &mo) == 3600) { a->secs += 1800; i = j + 3; continue; }
        if (is(t, j, "half") && unit(tk(t, j + 1), &mo) == 3600) { a->secs += 1800; i = j + 2; continue; }
        if (is(t, j, "a") && is(t, j + 1, "quarter")) j++;
        if (is(t, j, "quarter") && (is(t, j + 1, "of") ? is(t, j + 2, "an") && is(t, j + 3, "hour") : is(t, j + 1, "hour"))) {
            a->secs += 900;
            i = j + (is(t, j + 1, "of") ? 4 : 2);
            continue;
        }
        if (is(t, j, "a") || is(t, j, "an")) v = 1, k = 1;
        else if (is(t, j, "a") || !(k = num(t, j, &v))) break;
        j += k;
        if (is(t, j, ".") && isdigit((unsigned char)*tk(t, j + 1))) { part = tk(t, j + 1)[0] - '0'; j += 2; }
        if (is(t, j, "and") && is(t, j + 1, "a") && is(t, j + 2, "half")) { part = 5; j += 3; }
        const int u = unit(tk(t, j), &mo);
        if (!u && !mo) break;
        j++;
        if (is(t, j, "and") && is(t, j + 1, "a") && is(t, j + 2, "half") && !is(t, j + 3, "an")) { part = 5; j += 3; }
        if (mo) a->months += v * mo;
        else if (u >= 86400 && !(part && u == 86400)) a->days += v * (u / 86400) + (part ? 7 * part / 10 : 0);
        else a->secs += (int64_t)v * u + (int64_t)part * u / 10;
        i = j;
    }
    if (i > from) a->dur = true;
    return i - from;
}
static int month_of(const char *w)
{
    for (int m = 0; m < 12; m++) if (!strcmp(w, MONTH[m]) || (strlen(w) == 3 && !strncmp(w, MONTH[m], 3))) return m + 1;
    return !strcmp(w, "sept") ? 9 : 0;
}
static int th(const toks_t *t, int i) { static const char *const T[] = { "st", "nd", "rd", "th", NULL }; return in(tk(t, i), T); }
static int part_of_day(const char *w) { return !strcmp(w, "morning") ? 1 : !strcmp(w, "afternoon") || !strcmp(w, "evening") ? 2 : !strcmp(w, "night") ? 4 : 0; }
static void date(say_t *a, int y, int m, int d)
{
    a->given = true;
    a->year = y > 0;
    a->w = (rl_wall_t){ (int16_t)(y > 2099 ? 2099 : y), (int8_t)(m > 99 ? 99 : m), (int8_t)(d > 99 ? 99 : d), 0, 0 };
}

// One piece of a time at i; how many words it took. loose: only a time is in these words, so "5" alone is one
static int step(const toks_t *t, int i, say_t *a, bool loose, bool after)
{
    static const char *const THEN[] = { "", "to", "that", "am", "pm", "today", "tomorrow", "in", "please", NULL };
    static const char *const AT[] = { "at", "by", "around", "for", NULL };
    static const char *const LIKE[] = { "like", "about", "around", "just", "another", "exactly", NULL };
    static const char *const ON[] = { "on", "this", "next", "coming", "for", NULL };
    int v, k, m, p;
    // so long from now
    if (!a->dur && !a->timed) {
        const bool in_ = is(t, i, "in") || is(t, i, "within");
        say_t b = *a;
        if (in_ || loose) {
            int skip = in_ || is(t, i, "for");
            while (skip && in(tk(t, i + skip), LIKE)) skip++;
            if ((k = dur(t, i + skip, &b))) { *a = b; return skip + k + (is(t, i + skip + k, "from") && is(t, i + skip + k + 1, "now") ? 2 : 0); }
        } else if ((k = dur(t, i, &b)) && is(t, i + k, "from") && is(t, i + k + 1, "now")) { *a = b; return k + 2; }
    }
    // the day
    if (!a->given && !a->wday && !a->today && !a->dur) {
        const int d = is(t, i, "the") && is(t, i + 1, "day") ? 1 : 0;
        if (is(t, i + d, "day") && is(t, i + d + 1, "after") && is(t, i + d + 2, "tomorrow")) { a->days = 2; a->today = true; return d + 3; }
        if (is(t, i, "today")) { a->today = true; return 1; }
        if (is(t, i, "tomorrow")) { a->today = true; a->days = 1; return 1; }
        if (is(t, i, "tonight")) { a->today = true; a->mer = a->mer ? a->mer : 4; return 1; }
        if (is(t, i, "this") && (p = part_of_day(tk(t, i + 1)))) { a->today = true; if (!a->mer) a->mer = p; return 2; }
        if (is(t, i, "next") && is(t, i + 1, "week")) { a->today = true; a->days = 7; return 2; }
        k = in(tk(t, i), ON);
        if (k && is(t, i, "this") && is(t, i + 1, "coming")) k = 2;
        if (is(t, i, "on") && is(t, i + 1, "next")) k = 2;
        for (int d7 = 0; (k || loose || after) && d7 < 7; d7++)
            if (!strcmp(tk(t, i + k), DAY[d7]) || (loose && strlen(tk(t, i + k)) >= 3 && !strncmp(tk(t, i + k), DAY[d7], strlen(tk(t, i + k))))) { a->wday = d7 + 1; return k + 1; }
        k = is(t, i, "on") || is(t, i, "for");
        if (strlen(tk(t, i + k)) == 4 && isdigit((unsigned char)*tk(t, i + k)) && is(t, i + k + 1, "-") && is(t, i + k + 3, "-") && isdigit((unsigned char)*tk(t, i + k + 4))) {
            date(a, atoi(tk(t, i + k)), atoi(tk(t, i + k + 2)), atoi(tk(t, i + k + 4)));
            a->mer = 3;
            return k + 5 + is(t, i + k + 5, "t");
        }
        if ((k || loose) && isdigit((unsigned char)*tk(t, i + k)) && is(t, i + k + 1, "/") && isdigit((unsigned char)*tk(t, i + k + 2))) {
            const bool y = is(t, i + k + 3, "/") && strlen(tk(t, i + k + 4)) == 4;
            date(a, y ? atoi(tk(t, i + k + 4)) : 0, atoi(tk(t, i + k)), atoi(tk(t, i + k + 2)));
            return k + (y ? 5 : 3);
        }
        if ((m = month_of(tk(t, i + k))) && isdigit((unsigned char)*tk(t, i + k + 1)) && !is(t, i + k + 2, ":")) {
            int e = i + k + 2;
            e += th(t, e);
            const bool y = strlen(tk(t, e)) == 4 && isdigit((unsigned char)*tk(t, e));
            date(a, y ? atoi(tk(t, e)) : 0, m, atoi(tk(t, i + k + 1)));
            return e + y - i;
        }
        const int the = k + is(t, i + k, "the");
        if (isdigit((unsigned char)*tk(t, i + the))) {                         // "the 5th", "5 January", "the 5th of January"
            int e = i + the + 1;
            const bool nth = th(t, e);
            e += nth;
            const int of = is(t, e, "of");
            if ((m = month_of(tk(t, e + of)))) {
                const bool y = strlen(tk(t, e + of + 1)) == 4 && isdigit((unsigned char)*tk(t, e + of + 1));
                date(a, y ? atoi(tk(t, e + of + 1)) : 0, m, atoi(tk(t, i + the)));
                return e + of + 1 + y - i;
            }
            if (nth && (the || loose)) { date(a, 0, 0, atoi(tk(t, i + the))); return e - i; }
        }
    }
    // the part of the day: "in the morning", "tomorrow morning", "at night"
    if (!a->dur || a->days || a->months) {
        if (is(t, i, "in") && is(t, i + 1, "the") && (p = part_of_day(tk(t, i + 2)))) { if (!a->mer || a->mer == 4) a->mer = p; return 3; }
        if (is(t, i, "at") && is(t, i + 1, "night")) { if (!a->mer) a->mer = 4; return 2; }
        if (after && (p = part_of_day(tk(t, i)))) { if (!a->mer || a->mer == 4) a->mer = p; return 1; }
    }
    // the hour
    if (a->timed || (a->dur && a->secs)) return 0;
    const bool pre = in(tk(t, i), AT);
    k = i + pre;
    if (is(t, k, "noon") || is(t, k, "midday")) { a->timed = true; a->h = 12; a->mi = 0; a->mer = 3; return k + 1 - i; }
    if (is(t, k, "midnight")) { a->timed = true; a->h = 24; a->mi = 0; a->mer = 3; return k + 1 - i; }
    int h = 0, mi = 0, n = 0;
    bool sure = pre || loose || after;
    if (is(t, k, "a") && is(t, k + 1, "quarter")) k++;
    const bool half = is(t, k, "half") && is(t, k + 1, "past"), quarter = is(t, k, "quarter");
    const bool to = quarter && (is(t, k + 1, "to") || is(t, k + 1, "till"));
    if (half || to || (quarter && (is(t, k + 1, "past") || is(t, k + 1, "after")))) {
        if (!(n = num(t, k + 2, &h))) return 0;
        mi = half ? 30 : to ? 45 : 15;
        if (to) h = h == 1 ? 12 : h - 1;
        n += 2;
        sure = true;
    } else {
        if (!(n = num(t, k, &h))) return 0;
        if (is(t, k + n, "and") && is(t, k + n + 1, "a")) return 0;            // "two and a half minutes"
        if (is(t, k + n, ".") && strlen(tk(t, k + n + 1)) != 2) return 0;      // "2.5 minutes"
        // "ten past five", "10 to 5 to leave"; "at 5 to 10 people" isn't one
        if (sure && (is(t, k + n, "past") || is(t, k + n, "to")) && (v = num(t, k + n + 1, &mi)) && mi >= 1 && mi <= 12 && h < 60 &&
            (is(t, k + n, "past") || (h % 5 == 0 && in(tk(t, k + n + 1 + v), THEN)))) {
            const bool less = is(t, k + n, "to");
            const int x = h;
            h = less ? (mi == 1 ? 12 : mi - 1) : mi;
            mi = less ? 60 - x : x;
            n += 1 + v;
        } else if ((is(t, k + n, ":") || is(t, k + n, ".")) && isdigit((unsigned char)*tk(t, k + n + 1))) {
            mi = atoi(tk(t, k + n + 1));
            if (strlen(tk(t, k)) == 2 && *tk(t, k) == '0') a->mer = 3;         // "08:00": the 24-hour clock
            n += 2;
            if (is(t, k + n, ":")) n += 2;                                   // seconds
            sure = true;
        } else if (sure && !unit(tk(t, k + n + 1), &m) && (v = num(t, k + n, &mi)) && mi >= 10 && mi < 60) n += v;   // "eight thirty"
        else if (unit(tk(t, k + n), &m) || m) return 0;
        else mi = 0;
    }
    const char *w = tk(t, k + n);
    if (!strcmp(w, "oclock") || (!strcmp(w, "o") && is(t, k + n + 1, "clock"))) { n += *w && w[1] ? 1 : 2; sure = true; w = tk(t, k + n); }
    if (!strcmp(w, "am") || !strcmp(w, "pm") || (sure && (!strcmp(w, "a") || !strcmp(w, "p")) && is(t, k + n + 1, "m"))) {
        a->mer = *w == 'a' ? 1 : 2;
        n += w[1] ? 1 : 2;
        sure = true;
        if (h > 12) a->mer = 3;                                             // "17:00 pm"
    }
    if (!sure) return 0;
    a->timed = true;
    a->h = h;
    a->mi = mi;
    if (h > 12 || h == 0) a->mer = 3;
    if (h > 24 || mi > 59 || (h == 24 && mi)) a->bad = true;
    return k + n - i;
}

static bool repeats(const toks_t *t, bool loose)
{
    static const char *const EACH[] = { "day", "days", "morning", "afternoon", "evening", "night", "hour", "hours", "minute", "minutes", "week", "weeks", "weekday",
                                        "weekdays", "weekend", "month", "months", "year", "other", NULL };
    for (int i = 0; i < t->n; i++) {
        const char *w = tk(t, i), *n = tk(t, i + 1);
        if (!strcmp(w, "every") || !strcmp(w, "each")) {
            int v, k = num(t, i + 1, &v), mo = 0;
            if (in(n, EACH) || (k && (unit(tk(t, i + 1 + k), &mo) || mo))) return true;
            for (int d = 0; d < 7; d++) if (!strcmp(n, DAY[d])) return true;
        }
        if ((!strcmp(w, "daily") || !strcmp(w, "weekly") || !strcmp(w, "monthly") || !strcmp(w, "hourly") || !strcmp(w, "yearly")) && (loose || i == t->n - 1)) return true;
        const size_t l = strlen(w);
        for (int d = 0; d < 7 && l > 6 && w[l - 1] == 's'; d++) if ((loose || is(t, i - 1, "on")) && strlen(DAY[d]) == l - 1 && !strncmp(w, DAY[d], l - 1)) return true;
        if ((loose || is(t, i - 1, "on")) && (!strcmp(w, "weekdays") || !strcmp(w, "weekends"))) return true;
    }
    return false;
}

#define YEAR_S (366LL * 86400)
static rl_when_t resolve(const say_t *a, int64_t now, rl_item_t *it)
{
    if (a->bad) return RL_BAD;
    if (a->days > 40000 || a->months > 1200 || a->secs > 100 * YEAR_S) return RL_FAR;
    const rl_wall_t n = rl_wall(now);
    if (a->dur && (a->secs || (!a->days && !a->months))) {
        if (a->secs + a->days <= 0) return RL_BAD;
        it->kind = 'T';
        it->at = now + a->secs + a->days * 86400LL + a->months * 30LL * 86400;
        it->wall = (rl_wall_t){ 0 };
        it->secs = (int32_t)(it->at - now);
        return it->at - now > YEAR_S ? RL_FAR : RL_OK;
    }
    if (!a->timed && !a->dur) return RL_NO_TIME;
    int64_t day = days_of(n.y, n.mo, n.d);
    const int64_t today = day;
    bool own = a->given || a->wday || a->dur || a->days;                      // a day they named: never another one instead
    int again = 0;                                                         // ...but a week on, if that weekday's hour is over today
    if (a->dur) {
        rl_wall_t w = n;
        const int m = n.mo - 1 + a->months;
        w.y = (int16_t)(n.y + m / 12);
        w.mo = (int8_t)(m % 12 + 1);
        if (w.d > month_len(w.y, w.mo)) w.d = (int8_t)month_len(w.y, w.mo);
        day = days_of(w.y, w.mo, w.d) + a->days;
    } else if (a->wday) {
        const int wd = (int)((day + 4) % 7);
        day += (a->wday - 1 - wd + 7) % 7;
        again = 7;
    } else if (a->given) {
        rl_wall_t w = a->w;
        if (w.mo == 0) {                                                   // "the 5th": this month's, or the next that has one and isn't over
            w.y = n.y, w.mo = n.mo;
            for (int i = 0; i < 12 && (w.d > month_len(w.y, w.mo) || (!i && w.d < n.d)); i++) if (++w.mo > 12) w.mo = 1, w.y++;
        }
        if (w.mo < 1 || w.mo > 12 || w.d < 1 || w.d > month_len(2028, w.mo)) return RL_BAD;
        if (!a->year && a->w.mo) {
            w.y = n.y;
            if (days_of(w.y, w.mo, w.d) < today) w.y++;
            if (w.d > month_len(w.y, w.mo)) return RL_FAR;                  // 29 February, and none within a year
        }
        if (w.y < 2025) return RL_PAST;
        if (w.d > month_len(w.y, w.mo)) return RL_BAD;
        day = days_of(w.y, w.mo, w.d);
    } else day += a->days;
    // the hours it can be, the earliest first
    int h[2], k = 0, mi = a->mi;
    if (!a->timed) h[k++] = n.h, mi = n.mi;                                 // "in 3 days": at this time
    else if (a->mer == 3) h[k++] = a->h;
    else if (a->mer == 1) h[k++] = a->h % 12;
    else if (a->mer == 2) h[k++] = a->h % 12 + 12;
    else if (a->mer == 4) h[k++] = a->h == 12 ? 24 : a->h < 5 ? 24 + a->h : a->h + 12;
    const bool bare = a->timed && !a->mer;                                 // no half of the day said
    for (int more = 0; more < 3; more++) {
        if (bare) {   // today 7 to 11 (said before 6 AM: any) is the next one that comes; else 1 to 6 and 12 are PM, 7 to 11 AM
            const bool late = a->h < 7 || a->h == 12;
            k = 0;
            if (day == today && (n.h < 6 || !late)) h[k++] = a->h % 12, h[k++] = a->h % 12 + 12;
            else h[k++] = a->h % 12 + (late ? 12 : 0);
        }
        for (int i = 0; i < k; i++) {
            rl_wall_t w = { 0 };
            day_to(day + h[i] / 24, &w);
            w.h = (int8_t)(h[i] % 24);
            w.mi = (int8_t)mi;
            if (!wall_ok(w)) return RL_FAR;
            const int64_t at = rl_epoch(w);
            if (at <= now) continue;
            it->kind = 'W';
            it->wall = w;
            it->at = at;
            return at - now > YEAR_S ? RL_FAR : RL_OK;
        }
        if (a->given && !a->w.mo) {                                        // "the 5th", and its hour is over today: the next month's
            rl_wall_t w = { 0 };
            day_to(day, &w);
            do if (++w.mo > 12) w.mo = 1, w.y++; while (a->w.d > month_len(w.y, w.mo));
            day = days_of(w.y, w.mo, a->w.d);
            continue;
        }
        if (own && !again) break;
        day += again ? again : 1;                                          // over today: tomorrow
    }
    return RL_PAST;
}

rl_when_t rl_when(const char *when, int64_t now, rl_item_t *it)
{
    toks_t t;
    say_t a = { 0 };
    split(when, &t);
    if (repeats(&t, true)) return RL_REPEAT;
    int i = 0, k, took = 0;
    while (i < t.n) {
        if ((k = step(&t, i, &a, true, took > 0))) { i += k; took++; }
        else i++;                                                          // "please", "sharp"
    }
    return resolve(&a, now, it);
}

// ---------------------------------------------------------------- what they said
void rl_clean(char *out, size_t n, const char *text)
{
    size_t k = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p && n;) {
        if (*p <= ' ' || *p == 0x7F) { if (k && out[k - 1] != ' ' && k + 1 < n) out[k++] = ' '; p++; continue; }
        const size_t l = *p < 0x80 ? 1 : (*p & 0xE0) == 0xC0 ? 2 : (*p & 0xF0) == 0xE0 ? 3 : (*p & 0xF8) == 0xF0 ? 4 : 0;
        size_t j = 1;
        while (j < l && (p[j] & 0xC0) == 0x80) j++;
        if (!l || j < l) { p++; continue; }                                 // not a letter: left out
        if (k + l + 1 > n) break;
        memcpy(out + k, p, l);
        k += l;
        p += l;
    }
    while (k && out[k - 1] == ' ') k--;
    if (n) out[k] = 0;
}

typedef struct { int a, b; bool day, time; } span_t;
static int spans(const toks_t *t, span_t *s, int max)
{
    int n = 0;
    for (int i = 0; i < t->n && n < max;) {
        say_t a = { 0 };
        int j = i, k;
        while ((k = step(t, j, &a, false, j > i))) j += k;
        if (j == i) { i++; continue; }
        s[n++] = (span_t){ i, j, a.given || a.wday || a.today || a.dur, a.timed || (a.dur && a.secs) || (a.dur && !a.timed) };
        if (a.mer && !s[n - 1].day && !s[n - 1].time) s[n - 1].day = true;    // "in the morning"
        i = j;
    }
    return n;
}
static bool has(const toks_t *t, const char *const *l) { for (int i = 0; i < t->n; i++) if (in(tk(t, i), l)) return true; return false; }
static int find(const toks_t *t, const char *a, const char *b)
{
    for (int i = 0; i < t->n; i++) if (is(t, i, a) && (!b || is(t, i + 1, b))) return i;
    return -1;
}
static const char *const TIMER[] = { "timer", "timers", NULL };
static const char *const NOUN[] = { "reminder", "reminders", "timer", "timers", "alarm", "alarms", NULL };
static const char *const ALARM[] = { "alarm", "alarms", NULL };
static const char *const FILL[] = { "please", "thanks", "now", "ok", "okay", "and", "then", NULL };
static const char *const FRONT[] = { "set", "start", "make", "add", "create", "put", "give", "me", "a", "an", "the", "my", "our", "new", "another", "for", "to", "that", "about", "called", "named",
    "of", "on", "at", "with", "can", "could", "would", "will", "you", "please", "hey", "puffs", "i", "need", "want", "lets", "us", "in", "reminder", "reminders", "timer", "timers", "alarm", "alarms", "and", "some", NULL };
static const char *const ANY[] = { "cancel", "delete", "remove", "stop", "clear", "forget", "drop", "turn", "off", "all", "every", "everything", "one", "it", "from", "is", NULL };

static void slice(char *out, size_t n, const char *s, const toks_t *t, int a, int b)
{
    if (b > a) { const size_t k = strlen(out); if (k + 1 < n) snprintf(out + k, n - k, "%s%.*s", k ? " " : "", t->t[b - 1].b - t->t[a].a, s + t->t[a].a); }
}
void rl_route(const char *words, rl_ask_t *r)
{
    static const char *const DROP[] = { "cancel", "delete", "remove", "stop", "clear", "forget", "drop", NULL };
    static const char *const MAKE[] = { "set", "start", "make", "add", "create", "put", "give", NULL };
    static const char *const WHICH[] = { "what", "whats", "which", "list", "show", "read", "tell", "any", "how", "when", "whens", "have", "left", "check", NULL };
    static const char *const ALL[] = { "all", "every", "everything", "both", NULL };
    toks_t t;
    span_t sp[8];
    *r = (rl_ask_t){ .act = 's' };
    split(words, &t);
    static const char *const WHO[] = { "me", "us", "them", "him", "her", "user", NULL };
    int me = -1, past_me = 2;
    for (int i = 0; i < t.n && me < 0; i++)
        if (is(&t, i, "remind")) {
            const int the = is(&t, i + 1, "the");                                // "remind the user": GPT's own words for it
            if (in(tk(&t, i + 1 + the), WHO)) me = i, past_me = 2 + the;
        }
    const bool timer = has(&t, TIMER);
    r->alarm = me < 0 && has(&t, ALARM);
    if (me < 0) {
        r->only = timer ? 't' : has(&t, NOUN) && !r->alarm ? 'r' : 0;
        const bool make = has(&t, MAKE);
        if (has(&t, DROP) || (find(&t, "turn", NULL) >= 0 && find(&t, "off", NULL) >= 0)) r->act = has(&t, ALL) ? 'a' : 'c';
        else if (!make && has(&t, WHICH)) r->act = 'l';
        else if (timer) r->act = 't';
    }
    const int n = spans(&t, sp, 8);
    if (me < 0 && !timer && r->act == 's' && !n && !has(&t, MAKE)) r->act = 'l';     // "my reminders"
    if (r->act == 'l' || r->act == 'a') return;
    r->repeat = r->act != 'c' && repeats(&t, false);
    int from = me >= 0 ? me + past_me : 0, T = -1, D = -1;
    int pol = from;
    while (in(tk(&t, pol), FILL)) pol++;
    for (int i = 0; i < n; i++) {
        const bool lead = me >= 0 && (sp[i].a == pol || (sp[i].b <= me && me - sp[i].b <= 3));
        if (sp[i].time && (T < 0 || !(me >= 0 && (sp[T].a == pol || sp[T].b <= me)))) T = i;     // the one right after "remind me", else the last
        else if (!sp[i].time && (lead || D < 0 || sp[D].a != pol)) D = i;
    }
    // so long, with no "in": "a timer for 10 minutes", "a 10 minute timer"
    say_t a = { 0 };
    int ta = 0, tb = 0;
    if (T < 0 && me < 0 && timer)
        for (int i = 0, k; i < t.n; i++) if ((k = dur(&t, i, &a))) { ta = i; tb = i + k; break; }
    if (T >= 0) ta = sp[T].a, tb = sp[T].b;
    if (T >= 0 && (sp[T].day || (me >= 0 && sp[T].a == pol))) D = -1;           // what comes after a time said first belongs to the thing itself
    if (D >= 0) slice(r->when, sizeof(r->when), words, &t, sp[D].a, sp[D].b);
    if (tb) slice(r->when, sizeof(r->when), words, &t, ta, tb);
    // the rest is what it's about
    bool out[TOKS] = { 0 };
    for (int i = 0; i < t.n; i++) out[i] = i < from || (i >= ta && i < tb) || (D >= 0 && i >= sp[D].a && i < sp[D].b);
    int b = t.n;
    #define SKIP(i) while (i < t.n && out[i]) i++
    int i = 0;
    SKIP(i);
    if (me >= 0) {
        while (i < t.n && in(tk(&t, i), FILL)) { out[i] = true; SKIP(i); }
        if (is(&t, i, "to") || is(&t, i, "that") || is(&t, i, "about") || is(&t, i, "of") || is(&t, i, "for")) out[i] = true;
    } else {
        while (i < t.n && (in(tk(&t, i), FRONT) || (r->act == 'c' && in(tk(&t, i), ANY)))) { out[i] = true; SKIP(i); }
        while (b > 0 && (out[b - 1] || in(tk(&t, b - 1), FRONT))) out[--b] = true;
    }
    while (b > 0 && (out[b - 1] || in(tk(&t, b - 1), FILL))) out[--b] = true;
    char text[256] = "";
    for (int f = 0; f < t.n;) {
        if (out[f]) { f++; continue; }
        int e = f;
        while (e < t.n && !out[e]) e++;
        slice(text, sizeof(text), words, &t, f, e);
        f = e;
    }
    rl_clean(r->text, sizeof(r->text), text);
}
bool rl_left_ask(const char *words)
{
    toks_t t;
    split(words, &t);
    const int h = find(&t, "how", NULL);
    return h >= 0 && (is(&t, h + 1, "long") || (is(&t, h + 1, "much") && (is(&t, h + 2, "time") || is(&t, h + 2, "longer")))) && t.n - h <= 9 &&
           (find(&t, "left", NULL) >= 0 || find(&t, "longer", NULL) >= 0 || find(&t, "timer", NULL) >= 0);
}

// ---------------------------------------------------------------- the list
int rl_waiting(const rl_item_t *it, int n) { int k = 0; for (int i = 0; i < n; i++) k += !it[i].shown; return k; }
int64_t rl_next(const rl_item_t *it, int n)
{
    int64_t at = 0;
    for (int i = 0; i < n; i++) if (!it[i].shown && (!at || it[i].at < at)) at = it[i].at;
    return at;
}
int rl_match(const rl_item_t *it, int n, const char *words, const char *when, char only, int64_t now, uint32_t *ids)
{
    toks_t w, t;
    rl_item_t x = { 0 };
    int k = 0;
    split(words, &w);
    const rl_when_t r = *when ? rl_when(when, now, &x) : RL_NO_TIME;
    const bool timed = r == RL_OK;
    if (*when && !timed && r != RL_PAST && !w.n) return 0;
    for (int i = 0; i < n; i++) {
        if (it[i].shown || (only && (only == 't') != rl_timer(&it[i]))) continue;
        split(it[i].text, &t);
        bool ok = true;
        for (int j = 0; j < w.n && ok; j++) {
            if (in(tk(&w, j), FRONT) || in(tk(&w, j), ANY)) continue;
            ok = false;
            const size_t l = strlen(tk(&w, j));
            for (int m = 0; m < t.n && !ok; m++) ok = is(&t, m, tk(&w, j)) || (l > 3 && !strncmp(tk(&t, m), tk(&w, j), l));
        }
        if (ok && timed) {   // "the one at 5": of either half of the day
            const rl_wall_t a = rl_wall(it[i].at), b = rl_wall(x.at);
            ok = x.kind == 'T' ? llabs(it[i].at - x.at) <= 60 || it[i].secs == x.secs :   // (so much left, or so long at first)
                  a.h % 12 == b.h % 12 && a.mi == b.mi;
        }
        if (ok) ids[k++] = it[i].id;
    }
    return k;
}
static void one(char *b, size_t n, const rl_item_t *it, int64_t now)
{
    char t[64];
    *b = 0;
    if (rl_timer(it)) {
        rl_say_left(t, sizeof(t), it->at > now ? it->at - now : 0);
        snprintf(b, n, "a timer%s%s, %s left", *it->text ? ": " : "", it->text, t);
    } else {
        rl_say_time(t, sizeof(t), it->at, now);
        snprintf(b, n, "%s%s%s", t, *it->text ? ": " : "", it->text);
    }
}
void rl_list(char *out, size_t cap, const rl_item_t *it, int n, const uint32_t *ids, int k, int64_t now)
{
    bool said[RL_MAX] = { 0 };
    int left = 0;
    *out = 0;
    for (int i = 0; i < n; i++) {
        said[i] = it[i].shown;
        if (ids) { bool in_ = false; for (int j = 0; j < k; j++) in_ = in_ || ids[j] == it[i].id; said[i] = said[i] || !in_; }
        left += !said[i];
    }
    while (left) {
        int a = -1;
        for (int i = 0; i < n; i++) if (!said[i] && (a < 0 || it[i].at < it[a].at)) a = i;
        char b[RL_TEXT_MAX + 96];
        one(b, sizeof(b), &it[a], now);
        if (strlen(out) + strlen(b) + 24 > cap) { snprintf(b, sizeof(b), "; and %d more", left); put(out, cap, b); return; }
        if (*out) put(out, cap, "; ");
        put(out, cap, b);
        said[a] = true;
        left--;
    }
}
int64_t rl_deep_s(int64_t next, int64_t now, int64_t most)
{
    if (!next || now < RL_CLOCK_OK) return most;
    const int64_t d = next - RL_BOOT_S - now;
    return most && d >= most ? most : d < 1 ? 1 : d;
}
bool rl_deep_up(int64_t next, int64_t now) { return next && now > RL_CLOCK_OK && next - now <= RL_BOOT_S + 3; }

// ---------------------------------------------------------------- the file
static const char HEAD[] = "PRM1\n";
size_t rl_write(const rl_item_t *it, int n, char *out, size_t cap)
{
    size_t k = (size_t)snprintf(out, cap, "%s", HEAD);
    for (int i = 0; i < n; i++) {
        const rl_wall_t w = it[i].wall;
        const int l = snprintf(out + k, cap - k, "%c%c %lu %lld %ld %04d-%02d-%02dT%02d:%02d|%s\n", it[i].kind, it[i].shown ? 'S' : 'P', (unsigned long)it[i].id,
                               (long long)it[i].at, (long)it[i].secs, w.y, w.mo, w.d, w.h, w.mi, it[i].text);
        if (l < 0 || k + (size_t)l >= cap) return 0;
        k += (size_t)l;
    }
    return k;
}
int rl_read(const char *file, rl_item_t *it, int max, int *bad)
{
    int n = 0;
    *bad = 0;
    for (const char *p = file; *p;) {
        const size_t l = strcspn(p, "\n");
        char b[RL_TEXT_MAX + 100];
        const bool whole = p[l] == '\n', head = p == file && !strncmp(p, HEAD, sizeof(HEAD) - 1);
        rl_item_t x = { 0 };
        char s = 0;
        unsigned long id = 0;
        long long at = 0;
        long secs = 0;
        int y = 0, mo = 0, d = 0, h = 0, mi = 0, c = 0;
        if (head) { p += l + 1; continue; }
        bool ok = whole && l < sizeof(b);
        if (ok) {
            memcpy(b, p, l);
            b[l] = 0;
            ok = strlen(b) == l && sscanf(b, "%c%c %10lu %12lld %9ld %4d-%2d-%2dT%2d:%2d%n", &x.kind, &s, &id, &at, &secs, &y, &mo, &d, &h, &mi, &c) == 10 && b[c] == '|';
        }
        if (ok) {
            rl_clean(x.text, sizeof(x.text), b + c + 1);
            x.id = (uint32_t)id;
            x.at = at;
            x.secs = (int32_t)secs;
            x.shown = s == 'S';
            x.wall = (rl_wall_t){ (int16_t)y, (int8_t)mo, (int8_t)d, (int8_t)h, (int8_t)mi };
            ok = !strcmp(x.text, b + c + 1) && (s == 'S' || s == 'P') && id && at > RL_CLOCK_OK && at < 4102444800LL && (x.kind == 'T' ? !y || wall_ok(x.wall) : x.kind == 'W' && wall_ok(x.wall));
        }
        for (int i = 0; ok && i < n; i++) ok = it[i].id != x.id;
        if (ok && x.kind == 'W' && !x.shown) x.at = rl_epoch(x.wall);         // the rules for the clock may have changed since
        if (ok && n < max) it[n++] = x;
        else ++*bad;
        p += l + whole;
    }
    return n;
}

// ---------------------------------------------------------------- going off
rl_go_t rl_go(const rl_due_t *d)
{
    const char *hold = d->talk ? "a talk" : d->rec ? "a recording" : d->install ? "an install" : d->test ? "the silent test" : d->moving ? "a finger" : NULL;
    if (hold && d->held_s < RL_HOLD_S) return (rl_go_t){ .why = hold };
    const bool set_night = rl_quiet(d->at), night = rl_quiet(d->now);
    rl_go_t g = { .show = true };
    if (hold) g.why = "held long enough, only its card";
    else if (d->now - d->at - d->held_s > RL_LATE_S) {
        g.buzz = !night && !d->silent;
        g.why = "late, no sound";
    } else if (set_night) { g.buzz = true; g.why = "set for the quiet hours, only a buzz"; }
    else if (night) g.why = "quiet hours, only its card";
    else if (d->silent) g.why = "Silent, only its card";
    else { g.sound = g.buzz = true; g.why = "sound and buzz"; }
    if (g.buzz && d->since_s >= 0 && d->since_s < RL_QUIET_S) { g.sound = g.buzz = false; g.why = "right after another, only its card"; }
    g.wake = !hold && (g.buzz || !night);
    return g;
}
void rl_line(char *out, size_t n, const rl_item_t *it)
{
    char b[64];
    if (*it->text) { snprintf(out, n, "%s", it->text); return; }
    if (rl_timer(it)) { rl_say_left(b, sizeof(b), it->secs); snprintf(out, n, "Time's up: %s", b); return; }
    const rl_wall_t w = rl_wall(it->at);
    snprintf(out, n, "It's %d:%02d %s", (w.h + 11) % 12 + 1, w.mi, w.h < 12 ? "AM" : "PM");
}
void rl_title(char *out, size_t n, const rl_item_t *it, int64_t now)
{
    const bool timer = rl_timer(it);
    snprintf(out, n, "%s", timer ? "Timer" : "Reminder");
    if (now - it->at < 60) return;
    const rl_wall_t w = rl_wall(it->at), t = rl_wall(now);
    char b[24];
    put(out, n, ", ");
    if (days_of(w.y, w.mo, w.d) != days_of(t.y, t.mo, t.d)) { snprintf(b, sizeof(b), "%c%.2s %d, ", MONTH[w.mo - 1][0] - 32, MONTH[w.mo - 1] + 1, w.d); put(out, n, b); }
    snprintf(b, sizeof(b), "%d:%02d %s", (w.h + 11) % 12 + 1, w.mi, w.h < 12 ? "AM" : "PM");
    put(out, n, b);
}
void rl_unsay(char *s)
{
    static const char WAS[] = "Puffs can't set reminders yet: if asked, say so. ", NOW[] = "Your backend sets reminders and timers. ";
    char *p = s ? strstr(s, WAS) : NULL;
    if (!p) return;
    memcpy(p, NOW, sizeof(NOW) - 1);
    memmove(p + sizeof(NOW) - 1, p + sizeof(WAS) - 1, strlen(p + sizeof(WAS) - 1) + 1);
}
