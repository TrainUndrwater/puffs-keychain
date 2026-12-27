// bridge_addr_logic.h: the Mac's address kept, so a request to it doesn't look its .local name up each time
// Pure, host-tested (tests/host/test_bridge_addr.py).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BRIDGE_ADDR_REFRESH_MS 300000   // looked up again at most every 5 minutes, at a check-in (never on a request)

// url with its host swapped for ip ("http://name.local:8765/x" + "10.0.0.5" -> "http://10.0.0.5:8765/x").
// False (out empty) if the url has no host or it doesn't fit.
bool bridge_url_with_ip(const char *url, const char *ip, char *out, size_t n);
// the url's host into out ("name.local"); false if none
bool bridge_url_host(const char *url, char *out, size_t n);
// Look the name up now? Only at home, after a good check-in, with none kept or the kept one older than the refresh
bool bridge_addr_due(bool home, bool checkin_ok, bool have, int64_t now_ms, int64_t got_ms);
