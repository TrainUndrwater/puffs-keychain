#include "place_after_logic.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

static void flat(char *out, size_t n, const char *s)              // " the blue teapot ": small letters, one space around each word
{
    size_t k = 0;
    if (n < 3) { if (n) out[0] = 0; return; }
    out[k++] = ' ';
    for (const unsigned char *p = (const unsigned char *)s; *p && k < n - 2; p++) {
        if (*p == '\'') continue;
        if (*p == 0xE2 && p[1] == 0x80 && p[2] == 0x99) { p += 2; continue; }                 // a curly one
        if (*p == 0xC3 && (p[1] == 0xA9 || p[1] == 0x89)) { p++; out[k++] = 'e'; continue; }  // e with its accent
        if (isalnum(*p) || *p >= 0x80) out[k++] = (char)tolower(*p);
        else if (out[k - 1] != ' ') out[k++] = ' ';
    }
    if (out[k - 1] != ' ') out[k++] = ' ';
    out[k] = 0;
}
static const char *past(const char *f, int words)                 // f at a word's first letter: after so many of them. NULL: fewer
{
    for (; words > 0; words--) {
        const char *e = *f ? strchr(f, ' ') : NULL;
        if (!e) return NULL;
        f = e + 1;
    }
    return f;
}
static bool kind(const char *w, size_t n)                         // a word that says what it is, not which
{
    static const char *const K[] = { "the", "a", "and", "of", "at", "in", "on", "restaurant", "cafe", "bar", "grill", "bakery", "kitchen", "coffee",
        "house", "shop", "pizza", "pizzeria", "ice", "cream", NULL };
    for (const char *const *k = K; *k; k++) if (strlen(*k) == n && !strncmp(w, *k, n)) return true;
    return false;
}
static int own(const char *f, int words)                          // how many of the first ones are its own
{
    int n = 0;
    for (; words > 0; words--) { const size_t k = strcspn(f, " "); n += !kind(f, k); f += k + 1; }
    return n;
}
bool pa_named(const char *text, const char *name)
{
    char said[600], f[96], look[100];
    flat(said, sizeof(said), text);
    flat(f, sizeof(f), name);
    if (!f[1]) return false;
    if (strstr(said, f)) return true;
    const char *a = f + 1, *e;
    if (!strncmp(a, "the ", 4)) a += 4;
    if ((e = past(a, 2)) && own(a, 2) == 2) {
        snprintf(look, sizeof(look), " %.*s", (int)(e - a - 1), a);
        for (const char *p = said; (p = strstr(p, look)); p++) {
            const char *q = p + strlen(look);
            if (*q == ' ' || (*q == 's' && q[1] == ' ')) return true;
        }
    }
    if ((e = past(a, 3)) && own(a, 3) >= 1) {
        snprintf(look, sizeof(look), " %.*s", (int)(e - a), a);
        return strstr(said, look) != NULL;
    }
    return false;
}

static uint32_t id_of(const char *name)
{
    uint32_t h = 2166136261u;
    for (; *name; name++) h = (h ^ (uint32_t)tolower((unsigned char)*name)) * 16777619u;
    return h;
}
void pa_begin(pa_t *p) { memset(p, 0, sizeof(*p)); }
bool pa_hold(pa_t *p, const char *name, bool must, int64_t ms)
{
    if (p->on && p->must && (pa_named(name, p->name) || pa_named(p->name, name))) return false;
    for (int i = 0; i < p->up_n && i < PA_UP; i++) if (p->up[i] == id_of(name)) return false;
    snprintf(p->name, sizeof(p->name), "%s", name);
    p->said[0] = 0;
    p->since = ms;
    p->lined = false;
    p->must = must;
    p->on = true;
    return true;
}
void pa_words(pa_t *p, bool you, const char *t, int64_t ms)
{
    p->theirs = you;
    if (!p->on || p->lined) return;                               // (its line is out: the card follows, whatever is said)
    p->since = ms;
    if (you) return;
    size_t have = strlen(p->said), add = strlen(t);
    if (add >= sizeof(p->said)) { t += add - (sizeof(p->said) - 1); add = sizeof(p->said) - 1; }
    if (have + add >= sizeof(p->said)) {                          // its older half goes
        const size_t cut = have + add + 1 - sizeof(p->said) > have / 2 ? have + add + 1 - sizeof(p->said) : have / 2;
        memmove(p->said, p->said + cut, have - cut + 1);
        have -= cut;
    }
    memcpy(p->said + have, t, add + 1);
}
static pa_act_t shown(pa_t *p)
{
    p->up[p->up_n < PA_UP ? p->up_n++ : PA_UP - 1] = id_of(p->name);
    p->on = false;
    return PA_SHOW;
}
pa_act_t pa_tick(pa_t *p, bool looking, int64_t ms)
{
    if (!p->on) return PA_WAIT;
    if (p->lined) return ms - p->since >= PA_GAP_MS ? shown(p) : PA_WAIT;
    const bool named = pa_named(p->said, p->name);
    if (named && p->theirs) return shown(p);                      // said, and they are talking already
    if (p->must && !named) return PA_WAIT;
    if (looking && !named) p->since = ms;
    if (p->theirs || !p->said[0] || ms - p->since < (named ? PA_QUIET_MS : PA_UNNAMED_MS)) return PA_WAIT;
    p->lined = true;
    p->since = ms;
    return PA_SAY_LINE;
}
