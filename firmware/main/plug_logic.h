#pragma once
// Plugging in plays Music up, "like it's powering up" (owner, 19 Dec 3:41 PM): once per real plug-in (the
// edge from battery, never at boot or after an OTA restart), not within PLUG_BUZZ_GAP_MS of the last one (a
// flaky cable), never in the quiet hours (9:30 PM to 7 AM, or the clock unset), never over the Haptics app
// or another buzz. Host-tested (tests/host/test_plug_buzz.py).
#include <stdbool.h>
#include <stdint.h>
#define PLUG_BUZZ_GAP_MS 3000
bool plug_buzz_ok(bool plugged_edge, bool quiet, bool hlab_showing, bool busy, int64_t now_ms, int64_t last_ms);
