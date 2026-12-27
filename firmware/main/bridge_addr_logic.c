#include "bridge_addr_logic.h"
#include <string.h>
#include <stdio.h>

static const char *host_start(const char *url)
{
    const char *p = url ? strstr(url, "://") : NULL;
    return p ? p + 3 : NULL;
}

static size_t host_len(const char *h)
{
    size_t k = 0;
    while (h[k] && h[k] != ':' && h[k] != '/' && h[k] != '?') k++;
    return k;
}

bool bridge_url_host(const char *url, char *out, size_t n)
{
    if (!out || !n) return false;
    out[0] = 0;
    const char *h = host_start(url);
    if (!h) return false;
    size_t k = host_len(h);
    if (!k || k + 1 > n) return false;
    memcpy(out, h, k);
    out[k] = 0;
    return true;
}

bool bridge_url_with_ip(const char *url, const char *ip, char *out, size_t n)
{
    if (!out || !n) return false;
    out[0] = 0;
    const char *h = host_start(url);
    if (!h || !ip || !*ip) return false;
    size_t k = host_len(h);
    if (!k) return false;
    int w = snprintf(out, n, "%.*s%s%s", (int)(h - url), url, ip, h + k);
    if (w < 0 || (size_t)w >= n) { out[0] = 0; return false; }
    return true;
}

bool bridge_addr_due(bool home, bool checkin_ok, bool have, int64_t now_ms, int64_t got_ms)
{
    if (!home || !checkin_ok) return false;
    return !have || now_ms - got_ms >= BRIDGE_ADDR_REFRESH_MS;
}
