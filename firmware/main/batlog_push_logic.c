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
