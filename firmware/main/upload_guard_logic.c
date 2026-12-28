#include "upload_guard_logic.h"
#include <stdio.h>
#include <string.h>

const char *upload_in_use(char *buf, size_t n, int64_t now_ms, int64_t last_ms, const char *what)
{
    if (!buf || !n || last_ms <= 0 || now_ms - last_ms >= UPLOAD_GUARD_MS) return NULL;
    int s = now_ms > last_ms ? (int)((now_ms - last_ms) / 1000) : 0;
    if (!what || !strcmp(what, "touch")) snprintf(buf, n, "in use: touched %d s ago", s);
    else snprintf(buf, n, "in use: %s %d s ago", what, s);
    return buf;
}
