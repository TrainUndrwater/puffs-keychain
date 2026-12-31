// wishes_logic.h
#include "wishes_logic.h"
#include "sonos_find_logic.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void wi_read(wi_all_t *a, const char *text)
{
    memset(a, 0, sizeof(*a));
    unsigned v[2 + 3 * WI_EACH];
    if (sscanf(text, "W1 %x", &v[0]) != 1) return;
    a->seq = v[0];
    for (const char *p = strchr(text, '\n'); p && *++p && a->n < WI_MAX; p = strchr(p, '\n')) {
        if (!strchr(p, '\n')) return;               // the last line, cut short
        char *q = (char *)p;
        size_t k = 0;
        for (; k < sizeof(v) / sizeof(v[0]); k++) { char *e; v[k] = (unsigned)strtoul(q, &e, 16); if (e == q || (*e != ' ' && *e != '\n')) break; q = e; }
        if (k < sizeof(v) / sizeof(v[0]) || *q != '\n' || !v[0]) continue;
        wi_t *w = &a->w[a->n++];
        w->words = v[0];
        w->since = v[1];
        for (int i = 0; i < WI_EACH; i++) w->e[i] = (wi_one_t){ v[2 + 3 * i], v[3 + 3 * i], v[4 + 3 * i] };
        for (int i = 0; i < WI_EACH; i++) if (w->e[i].at > a->seq) a->seq = w->e[i].at;
    }
}
bool wi_write(const wi_all_t *a, char *out, size_t n)
{
    size_t k = (size_t)snprintf(out, n, "W1 %x\n", (unsigned)a->seq);
    for (int i = 0; i < a->n && k < n; i++) {
        const wi_t *w = &a->w[i];
        k += (size_t)snprintf(out + k, n - k, "%x %x", (unsigned)w->words, w->since);
        for (int j = 0; j < WI_EACH && k < n; j++) k += (size_t)snprintf(out + k, n - k, " %x %x %x", (unsigned)w->e[j].uri, (unsigned)w->e[j].title, (unsigned)w->e[j].at);
        if (k < n) k += (size_t)snprintf(out + k, n - k, "\n");
    }
    return k < n;
}
bool wi_else(const char *words)
{
    static const char *const SAID[] = { "else", "different", "another", "new", "other", "others", "surprise", "random" };
    for (size_t i = 0; i < sizeof(SAID) / sizeof(SAID[0]); i++) if (sf_word(words, SAID[i])) return true;
    return false;
}
static wi_t *of(const wi_all_t *a, uint32_t words)
{
    for (int i = 0; words && i < a->n; i++) if (a->w[i].words == words) return (wi_t *)&a->w[i];
    return NULL;
}
static bool is(const wi_one_t *e, uint32_t uri, uint32_t title) { return e->at && ((uri && e->uri == uri) || (title && e->title == title)); }
int wi_known(const wi_all_t *a, uint32_t words, wi_one_t out[WI_EACH])
{
    const wi_t *w = of(a, words);
    int n = 0;
    memset(out, 0, sizeof(*out) * WI_EACH);
    if (w) memcpy(out, w->e, sizeof(w->e));
    for (int i = 0; i < WI_EACH; i++) n += out[i].at != 0;
    return n;
}
int wi_pick(const wi_all_t *a, uint32_t words, const bool have[WI_EACH])
{
    const wi_t *w = of(a, words);
    int best = -1, n = 0;
    for (int i = 0; w && i < WI_EACH; i++) {
        if (!w->e[i].at || !have[i]) continue;
        n++;
        if (best < 0 || w->e[i].at < w->e[best].at) best = i;
    }
    return n && w->since < (n == 1 ? 2u : 3u) ? best : -1;   // every third time with one, every fourth with more: something new
}
void wi_started(wi_all_t *a, uint32_t words, int i)
{
    wi_t *w = of(a, words);
    if (!w || i < 0 || i >= WI_EACH || !w->e[i].at) return;
    w->since++;
    w->e[i].at = ++a->seq;
}
static uint32_t last(const wi_t *w) { uint32_t t = 0; for (int i = 0; i < WI_EACH; i++) if (w->e[i].at > t) t = w->e[i].at; return t; }
void wi_note(wi_all_t *a, uint32_t words, uint32_t uri, uint32_t title, bool searched)
{
    if (!words || (!uri && !title)) return;
    wi_t *w = of(a, words);
    if (!w) {
        int k = a->n;
        if (k < WI_MAX) a->n++;
        else { k = 0; for (int i = 1; i < WI_MAX; i++) if (last(&a->w[i]) < last(&a->w[k])) k = i; }
        w = &a->w[k];
        memset(w, 0, sizeof(*w));
        w->words = words;
    }
    int k = -1;
    for (int i = 0; i < WI_EACH && k < 0; i++) if (is(&w->e[i], uri, title)) k = i;
    if (k < 0) { k = 0; for (int i = 1; i < WI_EACH; i++) if (w->e[i].at < w->e[k].at) k = i; }   // a free place, or the oldest one's
    w->e[k] = (wi_one_t){ uri, title, ++a->seq };
    if (searched) w->since = 0;
}
void wi_drop(wi_all_t *a, uint32_t words, uint32_t uri, uint32_t title)
{
    wi_t *w = of(a, words);
    if (!w) return;
    for (int i = 0; i < WI_EACH; i++) if (is(&w->e[i], uri, title)) memset(&w->e[i], 0, sizeof(w->e[i]));
    if (last(w)) return;
    *w = a->w[--a->n];                              // nothing left of it
    memset(&a->w[a->n], 0, sizeof(a->w[0]));
}
