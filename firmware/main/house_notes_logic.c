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

static bool oldest_goes(house_t *h, bool once)
{
    for (int i = 0; i < h->n; i++) if (h->once[i] == once) return house_remove(h, i);
    return false;
}
static void lasting_fit(house_t *h, int most)
{
    int k = 0;
    for (int i = 0; i < h->n; i++) k += !h->once[i];
    for (; k > most; k--) oldest_goes(h, false);
}

bool house_add_kind(house_t *h, const char *line, bool once)
{
    char b[4 * HOUSE_LINE_MAX];
    int at;
    if (!house_clean(b, sizeof(b), line)) return false;
    if ((at = find(h, b)) >= 0) {
        if (!once && h->once[at]) { h->once[at] = false; lasting_fit(h, HOUSE_LASTING); }   // told again as a lasting one
        return false;
    }
    if (!once) lasting_fit(h, HOUSE_LASTING - 1);
    if (h->n == HOUSE_LINES) oldest_goes(h, true);   // (there is one: the lasting ones are HOUSE_LASTING at most)
    strcpy(h->t[h->n], b);
    h->once[h->n++] = once;
    return true;
}
bool house_add_line(house_t *h, const char *line)
{
    bool once = line && !strncmp(line, HOUSE_ONCE, 2);
    return house_add_kind(h, once ? line + 2 : line, once);
}
bool house_add(house_t *h, const char *line) { return house_add_kind(h, line, false); }

bool house_remove(house_t *h, int i)
{
    if (i < 0 || i >= h->n) return false;
    memmove(h->t[i], h->t[i + 1], (size_t)(h->n - 1 - i) * sizeof(h->t[0]));
    memmove(&h->once[i], &h->once[i + 1], (size_t)(h->n - 1 - i) * sizeof(h->once[0]));
    h->once[h->n - 1] = false;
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
        house_add_line(h, b);
        text += len + (text[len] == '\n');
    }
}

size_t house_write(const house_t *h, char *out, size_t n)
{
    size_t k = 0;
    if (n) out[0] = 0;
    for (int i = 0; i < h->n && k + strlen(h->t[i]) + 4 <= n; i++) k += (size_t)snprintf(out + k, n - k, "%s%s\n", h->once[i] ? HOUSE_ONCE : "", h->t[i]);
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
            else { strcpy(h->t[at], b); h->once[at] = h->once[at] && ops[i].once; }   // a person's line stays a lasting one
            did++;
        }
    }
    for (int i = had - 1; i >= 0; i--) if (gone[i]) house_remove(h, i);
    for (int i = 0; i < n; i++) if (ops[i].what == 'a' && house_add_kind(h, ops[i].line, ops[i].once)) did++;
    lasting_fit(h, HOUSE_LASTING);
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

void house_join(char *out, size_t n, const char *old, const char *now)
{
    if (!n) return;
    out[0] = 0;
    size_t b = now ? strlen(now) : 0, a = old && *old ? strlen(old) : 0;
    if (b > n - 1) { now += b - (n - 1); b = n - 1; while (b && ((unsigned char)*now & 0xC0) == 0x80) { now++; b--; } }
    size_t room = n - 1 - b, sep = a && b ? 2 : 0;
    if (a && room > sep) {
        const char *from = old;
        if (a + sep > room) {
            from = old + (a + sep - room);
            const char *nl = strchr(from, '\n');
            from = nl ? nl + 1 : old + a;
        }
        a = strlen(from);
        memcpy(out, from, a);
        if (a && sep) { memcpy(out + a, "\n\n", 2); a += 2; }
    } else a = 0;
    if (b) memcpy(out + a, now, b);
    out[a + b] = 0;
}

bool house_told(const char *w)
{
    static const char *const NO[] = { "who", "who's", "what", "what's", "when", "where", "where's", "why", "how", "which", "is", "are", "was", "were",
        "did", "does", "do", "can", "could", "will", "would", "should", "have", "has", "play", "pause", "stop", "skip", "set", "add", "remind", "send",
        "email", "turn", "tell", "show", "call", "find", "check", "read", "draw", "search", "look", "take", "make", "start", "open", "forget", "delete",
        "remove", "cancel", "never", "thanks", "thank" };
    static const char *const SOFT[] = { "hey", "hi", "puffs", "ok", "okay", "please", "um", "uh", "so", "and", "well" };
    if (!w || strchr(w, '?')) return false;
    int n = 0;
    bool first = true;
    while (*w) {
        w += strspn(w, " \n\t,.!;:-");
        size_t k = strcspn(w, " \n\t,.!;:");
        if (!k) break;
        bool soft = false;
        if (first) {
            for (size_t i = 0; i < sizeof(SOFT) / sizeof(*SOFT); i++) soft = soft || (strlen(SOFT[i]) == k && !strncasecmp(w, SOFT[i], k));
            for (size_t i = 0; !soft && i < sizeof(NO) / sizeof(*NO); i++) if (strlen(NO[i]) == k && !strncasecmp(w, NO[i], k)) return false;
        }
        if (!soft) { first = false; n++; }
        w += k;
    }
    return n >= 2;
}

bool house_for_call(const house_t *h, char *out, size_t n)
{
    if (!h->n) return false;
    int k = snprintf(out, n, "What this household has told you about what their cameras see (use it when it helps, don't recite it):");
    for (int i = 0; i < h->n && k > 0 && (size_t)k < n; i++) k += snprintf(out + k, n - (size_t)k, " %s%s", h->t[i], i + 1 < h->n ? ";" : ".");
    return k > 0 && (size_t)k < n;
}
