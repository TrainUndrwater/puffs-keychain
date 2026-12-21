#pragma once
// Plugging in USB plays "Purr, quick" as tuned in Taps (owner, 20 Dec 7:01 PM; Music up before, 19 Dec
// 3:41 PM): once per real plug-in, never at boot or after an OTA restart, not within PLUG_BUZZ_GAP_MS of
// the last one, never in the quiet hours (9:30 PM to 7 AM, or the clock unset), never over the Haptics app
// or another buzz. In Silent too: it's a vibration. Host-tested (tests/host/test_plug_buzz.py).
#include <stdbool.h>
#include <stdint.h>
#define PLUG_BUZZ_GAP_MS 3000
#define PLUG_SETTLE_MS   500   // in (or out) this long before it counts: a cable that bounces is not a plug-in
typedef struct { int8_t in, next; int64_t since; } plug_t;   // in: -1 = not read yet; next: a change being waited out
#define PLUG_INIT { -1, -1, 0 }
// every power reading. true: USB went in, and stayed in. The first reading is only where it starts.
bool plug_in_edge(plug_t *p, bool usb, int64_t now_ms);
static inline bool plug_settling(const plug_t *p) { return p->next >= 0; }   // read again in PLUG_SETTLE_MS
bool plug_buzz_ok(bool plugged_edge, bool quiet, bool hlab_showing, bool busy, int64_t now_ms, int64_t last_ms);
