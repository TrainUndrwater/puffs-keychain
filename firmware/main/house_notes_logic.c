// house_notes_logic.h: no hardware (tests/host/test_house_notes.py)
#include "house_notes_logic.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

static size_t whole_letters(const char *s, size_t n)   // n bytes or fewer, never through a letter
{
    size_t len = strlen(s);
    if (len <= n) return len;
    while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) n--;
    return n;
}

bool house_clean(char *out, size_t n, const char *line)
{
    size_t k = 0;
    if (!n) return false;
    out[0] = 0;
    if (!line) return false;
    for (const char *p = line; *p && k + 1 < n; p++) {
        char c = (unsigned char)*p < 0x20 || *p == 0x7F ? ' ' : *p;
        if (c == ' ' && (!k || out[k - 1] == ' ')) continue;
        out[k++] = c;
    }
    out[k] = 0;
    k = whole_letters(out, HOUSE_LINE_MAX < n - 1 ? HOUSE_LINE_MAX : n - 1);
    while (k > 0 && out[k - 1] == ' ') k--;
    out[k] = 0;
    return k > 0;
}

// ---- the list
static int find(const house_t *h, const char *line)
{
    for (int i = 0; i < h->n; i++) if (!strcasecmp(h->t[i], line)) return i;
    return -1;
}

bool house_add(house_t *h, const char *line)
{
    char b[4 * HOUSE_LINE_MAX];
    if (!house_clean(b, sizeof(b), line) || find(h, b) >= 0) return false;
    if (h->n == HOUSE_LINES) house_remove(h, 0);
    strcpy(h->t[h->n++], b);
    return true;
}

bool house_remove(house_t *h, int i)
{
    if (i < 0 || i >= h->n) return false;
    memmove(h->t[i], h->t[i + 1], (size_t)(h->n - 1 - i) * sizeof(h->t[0]));
    h->t[--h->n][0] = 0;
    return true;
}

void house_read(house_t *h, const char *text)
{
    memset(h, 0, sizeof(*h));
    char b[4 * HOUSE_LINE_MAX];
    while (text && *text) {
        size_t len = strcspn(text, "\n"), k = len < sizeof(b) - 1 ? len : sizeof(b) - 1;
        memcpy(b, text, k);
        b[k] = 0;
        house_add(h, b);
        text += len + (text[len] == '\n');
    }
}

size_t house_write(const house_t *h, char *out, size_t n)
{
    size_t k = 0;
    if (n) out[0] = 0;
    for (int i = 0; i < h->n && k + strlen(h->t[i]) + 2 <= n; i++) k += (size_t)snprintf(out + k, n - k, "%s\n", h->t[i]);
    return k;
}

int house_apply(house_t *h, const house_op_t *ops, int n)
{
    int did = 0;
    bool gone[HOUSE_LINES] = { false };
    int had = h->n;
    if (n > HOUSE_OPS) n = HOUSE_OPS;
    for (int i = 0; i < n; i++) {   // changes in place first
        int at = ops[i].n - 1;
        if (at < 0 || at >= had) continue;
        char b[4 * HOUSE_LINE_MAX];
        if (ops[i].what == 'r' && !gone[at]) { gone[at] = true; did++; }
        if (ops[i].what == 'c' && !gone[at] && house_clean(b, sizeof(b), ops[i].line) && strcmp(h->t[at], b)) {
            int j = find(h, b);
            if (j >= 0 && j != at) gone[at] = true;   // now the same as another
            else strcpy(h->t[at], b);
            did++;
        }
    }
    for (int i = had - 1; i >= 0; i--) if (gone[i]) house_remove(h, i);
    for (int i = 0; i < n; i++) if (ops[i].what == 'a' && house_add(h, ops[i].line)) did++;
    return did;
}

// ---- a call's words
void house_said_start(house_said_t *s) { s->n = 0; s->t[0] = 0; s->who = 0; }

static void say(house_said_t *s, const char *w)
{
    size_t len = strlen(w);
    if (len > HOUSE_SAID_MAX / 4) len = HOUSE_SAID_MAX / 4;
    if (s->n + len > HOUSE_SAID_MAX) {   // the older half goes, at a line's start when there is one
        size_t from = s->n / 2;
        const char *nl = strchr(s->t + from, '\n');
        if (nl) from = (size_t)(nl + 1 - s->t);
        else while (from < s->n && ((unsigned char)s->t[from] & 0xC0) == 0x80) from++;
        memmove(s->t, s->t + from, s->n - from + 1);
        s->n -= from;
    }
    memcpy(s->t + s->n, w, len);
    s->n += len;
    s->t[s->n] = 0;
}

void house_said_add(house_said_t *s, bool them, const char *words)
{
    int who = them ? 1 : 2;
    if (who != s->who) {
        say(s, s->who ? them ? "\nThem: " : "\nPuffs: " : them ? "Them: " : "Puffs: ");
        s->who = who;
    }
    say(s, words);
}

bool house_worth_asking(const house_said_t *s, bool about_video)
{
    static const char *const W[] = { "camera", "video", "clip", "driveway", "driveway", "yard", "porch", "doorbell", "forget", "remember" };
    bool them = false, any = false;
    for (const char *p = s->t; *p;) {
        size_t len = strcspn(p, "\n");
        if (!strncmp(p, "Them: ", 6)) them = true;
        else if (!strncmp(p, "Puffs: ", 7)) them = false;
        if (them && len > 6) {
            any = true;
            for (const char *q = p; q < p + len; q++)
                for (size_t i = 0; i < sizeof(W) / sizeof(*W); i++) if (!strncasecmp(q, W[i], strlen(W[i]))) return true;
        }
        p += len + (p[len] == '\n');
    }
    return about_video && any;
}

bool house_for_call(const house_t *h, char *out, size_t n)
{
    if (!h->n) return false;
    int k = snprintf(out, n, "What this household has told you about what their cameras see (use it when it helps, don't recite it):");
    for (int i = 0; i < h->n && k > 0 && (size_t)k < n; i++) k += snprintf(out + k, n - (size_t)k, " %s%s", h->t[i], i + 1 < h->n ? ";" : ".");
    return k > 0 && (size_t)k < n;
}
