// ota_guard_logic.h: a new build that can't reach the Wi-Fi gives itself back (26 Dec). A new build is marked good
// only once it has been up 60 s with an address on the Wi-Fi (ota.c); one that never joins stayed unmarked, so it
// couldn't take the next fix until something restarted it. Now: still unmarked and no Wi-Fi (an address, not the
// Mac: the Mac may be asleep) for 10 minutes, one restart, and the bootloader goes back to the build before it.
// Never through a call, a recording or a clip: it waits for them. Pure logic, host-tested (tests/host/test_ota_guard.py).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define OTA_NO_WIFI_MS   600000   // unmarked with no Wi-Fi this long since boot (or since it was last up): restart

// True: restart now (rolls the unmarked build back). last_up_ms: when Wi-Fi last had an address (0: never, boot).
bool ota_guard_restart(int64_t now_ms, int64_t last_up_ms, bool pending, bool wifi_up, bool busy);
