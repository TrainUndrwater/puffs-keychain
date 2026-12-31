#include "batlog_push_logic.h"
#include <string.h>

int batlog_push_drop(char *buf, int n, int k)
{
    if (k <= 0) return n;
    if (k >= n) { buf[0] = 0; return 0; }
    memmove(buf, buf + k, (size_t)(n - k));
    buf[n - k] = 0;
    return n - k;
}

static int lines(const char *s, int n)
{
    int k = 0;
    for (int i = 0; i < n; i++) k += s[i] == '\n';
    return k;
}

int batlog_push_add(char *buf, int n, int cap, const char *text)
{
    int t = (int)strlen(text);
    if (t >= cap) {   // more than fits on its own: its newest whole lines
        const char *s = text + (t - (cap - 1));
        const char *nl = strchr(s, '\n');
        s = nl ? nl + 1 : text + t;
        t = (int)strlen(s);
        memcpy(buf, s, (size_t)t);
        buf[t] = 0;
        return t;
    }
    if (n + t >= cap) {   // drop the oldest whole lines to make room
        int k = n + t - (cap - 1);
        while (k < n && buf[k - 1] != '\n') k++;
        n = batlog_push_drop(buf, n, k);
    }
    memcpy(buf + n, text, (size_t)t);
    buf[n + t] = 0;
    return n + t;
}

// A post's bytes are dropped from the front BEFORE new lines go in. Added first, a full buffer dropped its
// oldest lines to make room, and then the post's count dropped that many more from the new front: 90 lines
// (15:13:02-15:14:50) never reached the Mac, and the next line started mid-way ("4:50 +966s ...").
// While a post is out, lines that don't fit are skipped (counted) rather than moving the front under it.
int batlog_push_flush(char *buf, int n, int cap, const char *text, int sent, bool busy, int *skipped)
{
    n = batlog_push_drop(buf, n, sent);
    int t = (int)strlen(text);
    if (busy && n + t >= cap - 1) {
        for (const char *p = text; *p; p++) if (*p == '\n') (*skipped)++;
        return n;
    }
    int before = lines(buf, n) + lines(text, t);
    n = batlog_push_add(buf, n, cap, text);
    *skipped += before - lines(buf, n);   // the oldest that had to go: counted too (28 Dec: a whole minute went unsaid)
    return n;
}

bool batlog_push_due(int waiting, int cap, int64_t since_ms, bool last_ok)
{
    return since_ms >= BATLOG_PUSH_EVERY_MS || (last_ok && waiting > cap / 2 && since_ms >= BATLOG_PUSH_FULL_MS);
}
