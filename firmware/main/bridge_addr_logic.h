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

// A talk's way to the Mac (29 Dec 7:16 AM: the Mac asleep, its address dropped by a check-in that had just failed, so the
// press looked the name up: lwip asks 4 times over 7 s, outside the 3 s the call allows). In order: the kept address;
// the last one that worked on this network, given BRIDGE_LAST_OPEN_MS to open (a Mac that's awake opens well inside it);
// with neither, the name looked up for BRIDGE_LOOKUP_MS at most.
typedef enum { BA_KEPT, BA_LAST, BA_LOOKUP, BA_NONE } bridge_way_t;   // NONE: looked up, no answer
#define BRIDGE_LAST_OPEN_MS 1000
#define BRIDGE_LOOKUP_MS    1500
bridge_way_t bridge_addr_way(bool home, bool kept, bool last);
int bridge_open_ms(bridge_way_t way, int wait_ms, int spent_ms);   // how long the connect may take: all of it inside wait_ms
bool bridge_open_again(bridge_way_t way, int64_t took_ms, int before_ms);   // it failed at once: one more? (never on the last address)
const char *bridge_way_name(bridge_way_t way);
