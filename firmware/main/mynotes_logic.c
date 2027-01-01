// mynotes_logic.h: no hardware (tests/host/test_mynotes.py)
#include "mynotes_logic.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

static bool hex(const char *s, size_t n) { return strlen(s) == n && strspn(s, "0123456789abcdef") == n; }
bool mn_name_ok(const char *name) { return name && hex(name, MN_NAME); }
bool mn_stamp_ok(const char *s) { return s && *s && strlen(s) < MN_STAMP_MAX && hex(s, strlen(s)); }

bool mn_file_name(char *out, size_t n, int pack, const char *name)
{
    if (pack < 0 || pack >= MN_PACKS || !mn_name_ok(name)) return false;
    return snprintf(out, n, "%02d-%s", pack, name) < (int)n;
}

int mn_file_read(const char *f, char name[MN_NAME + 1])
{
    if (!f || strlen(f) != 3 + MN_NAME || !isdigit((unsigned char)f[0]) || !isdigit((unsigned char)f[1]) || f[2] != '-' ||
        !mn_name_ok(f + 3)) return -1;
    int i = (f[0] - '0') * 10 + f[1] - '0';
    if (i >= MN_PACKS) return -1;
    memcpy(name, f + 3, MN_NAME + 1);
    return i;
}

void mn_iv(const char *name, uint8_t iv[MN_NAME / 2])
{
    for (int i = 0; i < MN_NAME / 2; i++) {
        char b[3] = { name[2 * i], name[2 * i + 1], 0 };
        iv[i] = (uint8_t)strtol(b, NULL, 16);
    }
}

// ---- words
static bool in(const char *const *list, const char *w)
{
    for (; *list; list++) if (!strcmp(*list, w)) return true;
    return false;
}

static const char *const SMALL[] = { "the", "and", "for", "are", "was", "were", "what", "when", "where", "which", "who", "how",
    "why", "did", "does", "has", "have", "had", "can", "could", "would", "should", "will", "you", "your", "our", "his", "her",
    "their", "they", "them", "she", "him", "its", "that", "this", "these", "those", "there", "with", "from", "about", "into",
    "say", "said", "says", "tell", "told", "know", "any", "some", "all", "not", "but", "out", "get", "got", "let", "look",
    "find", "search", "check", "read", "show", "give", "please", "puffs", "note", "notes", "written", "wrote", "write", "down",
    "anything", "something", "mine", "been", "being", "just", "again", "okay", "hey", NULL };

void mn_terms(mn_terms_t *q, const char *s)
{
    memset(q, 0, sizeof(*q));
    while (s && *s && q->n < MN_TERMS) {
        while (*s && !isalnum((unsigned char)*s) && !((unsigned char)*s & 0x80)) s++;
        char w[sizeof(q->t[0])];
        size_t k = 0;
        bool digits = true, whole = true;
        for (; isalnum((unsigned char)*s) || ((unsigned char)*s & 0x80); s++) {   // other alphabets' letters as they are
            if (!strncmp(s, "\xE2\x80\x99", 3)) break;                            // a curly apostrophe
            digits = digits && isdigit((unsigned char)*s);
            if (k + 1 < sizeof(w)) w[k++] = (char)tolower((unsigned char)*s); else whole = false;
        }
        w[k] = 0;
        if (*s == '\'' || !strncmp(s, "\xE2\x80\x99", 3)) {   // "what's", "Sam's": the end goes
            s += *s == '\'' ? 1 : 3;
            while (isalpha((unsigned char)*s)) s++;
        }
        while (!whole && k && ((unsigned char)w[k - 1] & 0x80)) w[--k] = 0;   // never half a letter
        if ((k < 3 && !(digits && k)) || in(SMALL, w)) continue;
        bool had = false;
        for (int i = 0; i < q->n; i++) had = had || !strcmp(q->t[i], w);
        if (!had) strcpy(q->t[q->n++], w);
    }
}

static bool word(const char *s, const char *w)   // small letters, whole words
{
    size_t wl = strlen(w);
    for (const char *p = strstr(s, w); p; p = strstr(p + 1, w))
        if ((p == s || !isalnum((unsigned char)p[-1])) && !isalnum((unsigned char)p[wl])) return true;
    return false;
}

bool mn_wants(const char *words)
{
    static const char *const YES[] = { "note", "notes", "list", "lists", "wrote down", "written down", NULL };
    static const char *const CHANGES[] = { "add", "put", "take a", "make a", "make me", "start a", "create", "write down", "write a",
        "remove", "delete", "cross off", "check off", "remind", "remember", "send", "email", "emails", "mail", "inbox",
        "calendar", "camera", "cameras", "draft", NULL };
    char s[400];
    size_t k = 0;
    for (; words && words[k] && k + 1 < sizeof(s); k++) s[k] = (char)tolower((unsigned char)words[k]);
    s[k] = 0;
    bool yes = false;
    for (const char *const *w = YES; *w; w++) yes = yes || word(s, *w);
    for (const char *const *w = CHANGES; *w; w++) if (word(s, *w)) return false;
    return yes;
}

void mn_unsay(char *s)
{
    static const struct { const char *was, *now; } W[] = {
        { "reach their reminders, ", "reach their " },   // a kit from before 31 Dec: the Mac has no reminders either
        { ", notes, lists and ", " and " }, { "notes, lists and ", "" }, { "notes, lists, ", "" } };
    for (size_t i = 0; i < sizeof(W) / sizeof(W[0]); i++) {
        char *p = strstr(s, W[i].was);
        if (!p) continue;
        size_t a = strlen(W[i].was), b = strlen(W[i].now);
        memcpy(p, W[i].now, b);
        memmove(p + b, p + a, strlen(p + a) + 1);
    }
}

// ---- notes
bool mn_next(const char *p, size_t n, size_t *at, mn_note_t *o)
{
    while (*at < n && p[*at] != 1) (*at)++;
    if (*at >= n) return false;
    const char *s = p + *at + 1, *end = p + n;
    const char *next = memchr(s, 1, (size_t)(end - s));
    if (!next) next = end;
    *at = (size_t)(next - p);
    long long when = 0;
    const char *d = s;
    while (d < next && isdigit((unsigned char)*d) && when < 100000000000LL) when = when * 10 + (*d++ - '0');
    const char *nl = memchr(s, '\n', (size_t)(next - s));
    if (d == s || d >= next || *d != '\t' || !nl || nl < d) return mn_next(p, n, at, o);   // not one of ours: past it
    *o = (mn_note_t){ .path = d + 1, .path_n = (int)(nl - d - 1), .text = nl + 1, .text_n = (int)(next - nl - 1), .changed = when };
    while (o->text_n && isspace((unsigned char)o->text[o->text_n - 1])) o->text_n--;
    return true;
}

// w (small letters) in s from i on; -1: none
static int find(const char *s, int n, const char *w, int wl, int i)
{
    for (; i + wl <= n; i++) {
        int k = 0;
        while (k < wl && tolower((unsigned char)s[i + k]) == (unsigned char)w[k]) k++;
        if (k == wl) return i;
    }
    return -1;
}

void mn_look(const mn_terms_t *q, const mn_note_t *o, mn_seen_t *seen)
{
    memset(seen->count, 0, sizeof(seen->count));
    seen->in_path = 0;
    seen->changed = o->changed;
    for (int t = 0; t < q->n; t++) {
        int wl = (int)strlen(q->t[t]), c = 0;
        if (find(o->path, o->path_n, q->t[t], wl, 0) >= 0) { seen->in_path |= (uint8_t)(1 << t); c++; }
        for (int i = 0; c < 5 && (i = find(o->text, o->text_n, q->t[t], wl, i)) >= 0; i += wl) c++;
        seen->count[t] = (uint8_t)c;
    }
}

int mn_best(const mn_terms_t *q, const mn_seen_t *seen, int n, int best[MN_BEST])
{
    float worth[MN_TERMS] = { 0 }, score[MN_BEST];
    int have = 0;
    for (int t = 0; t < q->n; t++) {
        int in_notes = 0;
        for (int i = 0; i < n; i++) in_notes += seen[i].count[t] > 0;
        worth[t] = 1.0f + sqrtf((float)n / (float)(1 + in_notes));
    }
    for (int i = 0; i < n; i++) {
        float s = 0;
        for (int t = 0; t < q->n; t++)
            if (seen[i].count[t]) s += worth[t] * sqrtf(seen[i].count[t]) + (seen[i].in_path >> t & 1 ? 2 * worth[t] : 0);
        if (q->n && s <= 0) continue;
        int at = have;
        while (at && (s > score[at - 1] || (s == score[at - 1] && seen[i].changed > seen[best[at - 1]].changed))) at--;
        if (at >= MN_BEST) continue;
        if (have < MN_BEST) have++;
        for (int k = have - 1; k > at; k--) { best[k] = best[k - 1]; score[k] = score[k - 1]; }
        best[at] = i;
        score[at] = s;
    }
    return have;
}

// ---- the answer's words
static size_t put(char *out, size_t k, size_t n, const char *s, int sn)   // whole letters only
{
    if (k + 1 >= n) return k;
    size_t room = n - 1 - k, take = (size_t)sn;
    if (take > room) {
        take = room;
        while (take && ((unsigned char)s[take] & 0xC0) == 0x80) take--;
    }
    memcpy(out + k, s, take);
    out[k + take] = 0;
    return k + take;
}

#define WHOLE 700      // a note this short is given whole
#define LINE  300
static bool matches(const mn_terms_t *q, const char *s, int n)
{
    for (int t = 0; t < q->n; t++) if (find(s, n, q->t[t], (int)strlen(q->t[t]), 0) >= 0) return true;
    return false;
}

size_t mn_snippet(const mn_terms_t *q, const mn_note_t *o, char *out, size_t k, size_t n)
{
    char day[24] = "";
    time_t when = (time_t)o->changed;
    struct tm tm;
    localtime_r(&when, &tm);
    strftime(day, sizeof(day), ", %a %Y-%m-%d", &tm);
    int pn = o->path_n > 3 && find(o->path + o->path_n - 3, 3, ".md", 3, 0) == 0 ? o->path_n - 3 : o->path_n;
    k = put(out, k, n, " [", 2);
    k = put(out, k, n, o->path, pn);
    k = put(out, k, n, day, (int)strlen(day));
    k = put(out, k, n, "] ", 2);
    bool whole = o->text_n <= WHOLE || !matches(q, o->text, o->text_n);   // found by its name only (or the newest): its start
    const char *end = o->text + o->text_n, *prev = NULL;
    int prev_n = 0, used = 0;
    bool gave_prev = true, after = false;
    for (const char *s = o->text; s < end && used < WHOLE;) {
        const char *nl = memchr(s, '\n', (size_t)(end - s));
        int ln = (int)((nl ? nl : end) - s), sn = ln;
        const char *l = s;
        while (sn && isspace((unsigned char)*l)) { l++; sn--; }
        bool hit = whole || matches(q, l, sn);
        const char *give[2] = { hit && !gave_prev ? prev : NULL, hit || after ? l : NULL };   // the line before, this one
        int give_n[2] = { prev_n, sn };
        for (int g = 0; g < 2; g++) {
            int gn = give_n[g] > (whole ? WHOLE : LINE) ? (whole ? WHOLE : LINE) : give_n[g];
            if (!give[g] || !gn) continue;
            while (gn < give_n[g] && gn && ((unsigned char)give[g][gn] & 0xC0) == 0x80) gn--;
            if (used) k = put(out, k, n, " | ", 3);
            k = put(out, k, n, give[g], gn);
            used += gn;
        }
        if (sn) { prev = l; prev_n = sn; gave_prev = give[1] != NULL; after = hit; }
        s = nl ? nl + 1 : end;
    }
    return k;
}

bool mn_same(const mn_note_t *a, const mn_note_t *b)
{
    return a->path_n == b->path_n && !strncasecmp(a->path, b->path, (size_t)a->path_n);
}

void mn_look_more(const mn_terms_t *q, const mn_note_t *more, mn_seen_t *seen)
{
    mn_seen_t m;
    mn_look(q, more, &m);
    for (int t = 0; t < q->n; t++) {
        int c = seen->count[t] + m.count[t] - (m.in_path >> t & 1);   // (the name counts once)
        seen->count[t] = (uint8_t)(c > 5 ? 5 : c);
    }
    if (m.changed > seen->changed) seen->changed = m.changed;
}

size_t mn_more(const mn_note_t *more, char *out, size_t k, size_t n)
{
    const char *end = more->text + more->text_n;
    if (!more->text_n) return k;             // all of it was taken out again
    k = put(out, k, n, " | added since on Puffs:", 24);
    for (const char *s = more->text; s < end;) {
        const char *nl = memchr(s, '\n', (size_t)(end - s));
        k = put(out, k, n, s == more->text ? " " : " | ", s == more->text ? 1 : 3);
        k = put(out, k, n, s, (int)((nl ? nl : end) - s));
        s = nl ? nl + 1 : end;
    }
    return k;
}

void mn_age(char *out, size_t n, long long s)
{
    if (s <= 0) snprintf(out, n, "unknown");
    else if (s < 90 * 60) snprintf(out, n, "under two hours");
    else if (s < 36 * 3600) snprintf(out, n, "about %lld hours", (s + 1800) / 3600);
    else snprintf(out, n, "about %lld days", (s + 43200) / 86400);
}
const char *mn_stop_words(mn_stop_t s)
{
    static const char *const W[] = { "no answer from the Mac", "the Mac had none to give", "the Mac's answer was cut short", "the card didn't take it",
                                     "the Mac's list made no sense", "no memory", "Puffs in use" };
    return (unsigned)s < sizeof(W) / sizeof(W[0]) ? W[s] : "?";
}
