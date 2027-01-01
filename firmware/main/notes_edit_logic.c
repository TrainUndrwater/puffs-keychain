// notes_edit_logic.h: no hardware (tests/host/test_notes_edit.py)
#include "notes_edit_logic.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "notes_add_logic.h"

static void trim(const char **s, int *n)
{
    while (*n && isspace((unsigned char)**s)) { ++*s; --*n; }
    while (*n && isspace((unsigned char)(*s)[*n - 1])) --*n;
}
// the next line of text, trimmed; empty ones left out. false: no more
static bool next(const char *text, size_t n, size_t *at, const char **s, int *ln)
{
    while (*at < n) {
        const char *b = text + *at, *nl = memchr(b, '\n', n - *at);
        *s = b;
        *ln = (int)((nl ? nl : text + n) - b);
        *at += (size_t)*ln + 1;
        trim(s, ln);
        if (*ln) return true;
    }
    return false;
}

size_t ne_apply(const rm_asks_t *q, bool had, char *b, size_t n, size_t cap)
{
    size_t at = 0;
    mn_note_t o;
    bool any = false;
    for (int i = 0; i < q->n; i++) any = any || ((q->a[i].op == 'C' || q->a[i].op == 'D') && !(had && q->a[i].sent));
    while (any && mn_next(b, n, &at, &o)) {
        bool mine = false;
        for (int i = 0; i < q->n; i++) mine = mine || (rm_edits(q->a[i].op) && (int)strlen(q->a[i].to) == o.path_n && !strncasecmp(q->a[i].to, o.path, (size_t)o.path_n));
        if (!mine) continue;
        size_t s = (size_t)(o.text - b), e = s + (size_t)o.text_n;
        while (s < e) {
            const char *nl = memchr(b + s, '\n', e - s), *l = b + s;
            size_t ln = nl ? (size_t)(nl - b) - s : e - s;
            int k = (int)ln, was;
            trim(&l, &k);
            const size_t from = (size_t)(l - b);
            was = k;
            const int is = rm_line_now(q, had, 0, o.path, o.path_n, &l, &k);
            if (!is) {                       // with its line end
                const size_t cut = ln + (nl != NULL);
                memmove(b + s, b + s + cut, n - s - cut);
                n -= cut; e -= cut; at -= cut;
                continue;
            }
            if (is == 2 && n + (size_t)k <= cap + (size_t)was) {
                memmove(b + from + k, b + from + was, n - from - (size_t)was);
                memcpy(b + from, l, (size_t)k);
                ln = ln + (size_t)k - (size_t)was; n = n + (size_t)k - (size_t)was;
                e = e + (size_t)k - (size_t)was; at = at + (size_t)k - (size_t)was;
            }
            s += ln + 1;
        }
    }
    return n;
}

int ne_mark(const char *s, int n)
{
    int k = 0;
    while (k < n && isdigit((unsigned char)s[k])) k++;
    if (k && k < 4 && k + 1 < n && (s[k] == '.' || s[k] == ')') && s[k + 1] == ' ') k += 2;
    else {
        k = 0;
        while (k < n && (s[k] == '#' || s[k] == '>')) k++;
        if (k) { if (k < n && s[k] == ' ') k++; else k = 0; }
        else if (n > 1 && strchr("-*+", s[0]) && s[1] == ' ') k = 2;
        else if (n > 3 && !strncmp(s, "\xE2\x80\xA2", 3)) k = 3;
    }
    if (k && k + 3 < n && s[k] == '[' && s[k + 2] == ']' && s[k + 3] == ' ') k += 4;
    while (k && k < n && s[k] == ' ') k++;
    return k;
}

int ne_times(const char *text, size_t n, const char *line, int ln)
{
    const char *s;
    int k, times = 0;
    for (size_t at = 0; next(text, n, &at, &s, &k);) times += k == ln && !memcmp(s, line, (size_t)k);
    return times;
}

ne_which_t ne_which(const char *text, size_t n, const char *line, ne_like_t *l)
{
    int wn = (int)strlen(line), best = 0, k;
    const char *s;
    char want[RM_ADD_MAX + 1], squashed[RM_ADD_MAX + 1], a[RM_ADD_MAX + 1], b[RM_ADD_MAX + 1];
    trim(&line, &wn);
    memset(l, 0, sizeof(*l));
    const int mark = ne_mark(line, wn);
    snprintf(want, sizeof(want), "%.*s", wn - mark, line + mark);
    na_squash(squashed, sizeof(squashed), want, (int)strlen(want));
    for (size_t at = 0; wn && next(text, n, &at, &s, &k);) {
        int how = k == wn && !memcmp(s, line, (size_t)k) ? 3 : 0;   // 3: that very line. 2: its words, whatever stands before them. 1: every word is in it
        if (!how && *s != '#') {
            const int m = ne_mark(s, k);
            na_squash(a, sizeof(a), s + m, k - m);
            snprintf(b, sizeof(b), "%.*s", k - m, s + m);
            how = *squashed && !strcmp(a, squashed) ? 2 : na_inside(want, b) ? 1 : 0;
        }
        if (!how || how < best) continue;
        if (how > best) { best = how; l->n = 0; }
        bool had = false;
        for (int i = 0; i < l->n && i < NE_LIKE; i++) had = had || (l->len[i] == k && !memcmp(l->s[i], s, (size_t)k));
        if (had) continue;
        if (l->n < NE_LIKE) { l->s[l->n] = s; l->len[l->n] = k; }
        l->n++;
    }
    return !l->n ? NE_NONE : l->n > 1 ? NE_SEVERAL : ne_times(text, n, l->s[0], l->len[0]) > 1 ? NE_TWICE : NE_ONE;
}

int ne_new(char out[RM_EDIT_MAX + 1], const char *line, int n, const char *w)
{
    int wn = (int)strlen(w), k = ne_mark(line, n);
    trim(&w, &wn);
    const int m = ne_mark(w, wn);              // it gave the mark too: a ticked box stays one
    const bool box = m && k && *w == *line && memchr(w, '[', (size_t)m);
    if (box) k = 0;
    else if (k) { w += m; wn -= m; }
    if (wn <= (box ? m : 0)) return 0;
    if (k + wn > RM_EDIT_MAX) return -1;
    memcpy(out, line, (size_t)k);
    bool gap = false;
    for (int i = 0; i < wn; i++) {
        if ((unsigned char)w[i] <= ' ' || w[i] == 0x7F) { gap = true; continue; }
        if (gap) out[k++] = ' ';
        gap = false;
        out[k++] = w[i];
    }
    out[k] = 0;
    return k;
}

// ---- the lines that went: "D0 1767225600 <id> <by, or -> Lists/Shopping.md\t- [ ] milk\n"
size_t ne_write(const ne_keep_t *q, char *out, size_t n)
{
    size_t k = 0;
    if (n) out[0] = 0;
    for (int i = 0; i < q->n; i++) {
        const ne_kept_t *e = &q->k[i];
        int w = snprintf(out + k, n - k, "%c%d %lld %s %s %s\t%s\n", e->op, e->tell, e->at, e->id, e->by[0] ? e->by : "-", e->to, e->text);
        if (w < 0 || (size_t)w >= n - k) { out[k] = 0; break; }
        k += (size_t)w;
    }
    return k;
}

static bool id_at(const char *s, const char *end) { return end - s > RM_ID && strspn(s, "0123456789abcdef") == RM_ID && s[RM_ID] == ' '; }
void ne_read(ne_keep_t *q, const char *t)
{
    memset(q, 0, sizeof(*q));
    while (t && *t && q->n < NE_KEPT) {
        const char *end = strchr(t, '\n');
        if (!end) break;
        ne_kept_t *e = &q->k[q->n];
        char *d;
        if ((*t == 'D' || *t == 'C') && t[1] >= '0' && t[1] <= '2' && t[2] == ' ') {
            *e = (ne_kept_t){ .op = *t, .tell = t[1] - '0', .at = strtoll(t + 3, &d, 10) };
            const char *s = d;
            if (*s == ' ' && id_at(++s, end)) {
                memcpy(e->id, s, RM_ID);
                s += RM_ID + 1;
                if (id_at(s, end)) { memcpy(e->by, s, RM_ID); s += RM_ID + 1; } else s += 2 * (s[0] == '-' && s[1] == ' ');
                const char *tab = memchr(s, '\t', (size_t)(end - s));
                if (tab && tab > s && tab - s <= RM_TO_MAX && end - tab > 1 && end - tab - 1 <= RM_ADD_MAX) {
                    memcpy(e->to, s, (size_t)(tab - s));
                    memcpy(e->text, tab + 1, (size_t)(end - tab - 1));
                    q->n++;
                }
            }
        }
        t = end + 1;
    }
    if (q->n < NE_KEPT) memset(&q->k[q->n], 0, sizeof(q->k[0]));
}

static bool on_way(const rm_asks_t *q, const char *id)
{
    for (int i = 0; i < q->n; i++) if (rm_edits(q->a[i].op) && !strcmp(q->a[i].id, id)) return true;
    return false;
}
static void out(ne_keep_t *k, int i)
{
    memmove(&k->k[i], &k->k[i + 1], (size_t)(--k->n - i) * sizeof(k->k[0]));
    memset(&k->k[k->n], 0, sizeof(k->k[0]));
}

bool ne_keep(ne_keep_t *k, const rm_asks_t *q, const rm_ask_t *a, long long now)
{
    for (int i = 0; i < k->n && k->n >= NE_KEPT; i++)
        if (!k->k[i].tell && !k->k[i].by[0] && k->k[i].at && k->k[i].at < now - NE_DAYS * 86400LL && !on_way(q, k->k[i].id)) { out(k, i); break; }
    if (k->n >= NE_KEPT) return false;
    ne_kept_t *e = &k->k[k->n++];
    *e = (ne_kept_t){ .op = a->op, .at = now };
    strcpy(e->id, a->id);
    strcpy(e->to, a->to);
    strcpy(e->text, a->text);
    return true;
}
void ne_drop(ne_keep_t *k, const char *id) { for (int i = 0; i < k->n; i++) if (!strcmp(k->k[i].id, id)) { out(k, i); return; } }

void ne_answer(ne_keep_t *k, const char *id, bool done)
{
    for (int i = k->n - 1; i >= 0; i--) {
        ne_kept_t *e = &k->k[i];
        if (!strcmp(e->id, id) && !done) e->tell = 1;
        if (strcmp(e->by, id)) continue;
        if (done) { out(k, i); continue; }       // it is in the note again
        e->by[0] = 0;
        if (e->op == 'D' && !e->tell) e->tell = 2;   // (a change back is an entry of its own, and that one tells)
    }
}
void ne_settle(ne_keep_t *k, const rm_asks_t *q) { for (int i = 0; i < k->n; i++) if (k->k[i].by[0] && !on_way(q, k->k[i].by)) k->k[i].by[0] = 0; }

int ne_words(const ne_kept_t *e, bool now, const char **s)
{
    const char *sep = e->op == 'C' ? strchr(e->text, RM_SEP) : NULL;
    *s = now && sep ? sep + 1 : e->text;
    return now ? sep ? (int)strlen(sep + 1) : 0 : sep ? (int)(sep - e->text) : (int)strlen(e->text);
}

int ne_back(const ne_keep_t *k, const char *to, const char *words, char *like, size_t n)
{
    int best = 0, at = -1, many = 0, got[NE_LIKE];
    char a[RM_ADD_MAX + 1], b[RM_ADD_MAX + 1], want[RM_ADD_MAX + 1];
    int wn = (int)strlen(words);
    trim(&words, &wn);
    const int mark = ne_mark(words, wn);
    snprintf(want, sizeof(want), "%.*s", wn - mark, words + mark);
    na_squash(a, sizeof(a), want, (int)strlen(want));
    for (int i = k->n - 1; i >= 0; i--) {      // the newest first
        const ne_kept_t *e = &k->k[i];
        int how = 0;
        if (e->by[0] || e->tell == 1) continue;
        if (!wn) return i;
        for (int now = 0; now < 2; now++) {
            const char *s;
            const int ln = ne_words(e, now, &s), m = ne_mark(s, ln);
            char line[RM_ADD_MAX + 1];
            snprintf(line, sizeof(line), "%.*s", ln - m, s + m);
            na_squash(b, sizeof(b), line, (int)strlen(line));
            const int h = *a && !strcmp(a, b) ? 2 : ln && na_inside(want, line) ? 1 : 0;
            if (h > how) how = h;
        }
        if (how) how = 2 * how + (*to && na_inside(to, e->to));   // the same line went from two notes: the one they named
        if (!how || how < best) continue;
        if (how > best) { best = how; many = 0; at = i; }
        bool had = false;
        for (int j = 0; j < many && j < NE_LIKE; j++) had = had || (!strcmp(k->k[got[j]].text, e->text) && !strcasecmp(k->k[got[j]].to, e->to));
        if (had) continue;
        if (many < NE_LIKE) got[many] = i;
        many++;
    }
    if (many < 2) return at;
    size_t o = 0;
    if (n) like[0] = 0;
    for (int j = 0; j < many && j < NE_LIKE; j++) {
        const char *s;
        char title[RM_TO_MAX + 1];
        const int ln = ne_words(&k->k[got[j]], false, &s), m = ne_mark(s, ln);
        na_title(title, sizeof(title), 'N', k->k[got[j]].to);
        int w = snprintf(like + o, n - o, "%s%.*s (%s)", j ? "; " : "", ln - m, s + m, title);
        if (w < 0 || (size_t)w >= n - o) { like[o] = 0; break; }
        o += (size_t)w;
    }
    return -2;
}

int ne_tell(const ne_keep_t *k) { for (int i = 0; i < k->n; i++) if (k->k[i].tell) return i; return -1; }
