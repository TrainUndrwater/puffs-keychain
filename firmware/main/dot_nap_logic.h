#pragma once
// The green dot naps (owner, 20 Dec 8:36 AM: in the dot the processor only watches the accelerometer
// and comes up every 5 minutes for Wi-Fi). Light sleep only when all of these hold: the dot is up and
// has been for DOT_NAP_SETTLE_MS (its frame is on the panel), on battery (never on the charger, where
// USB and the shelf rules need it up), Wi-Fi off (the camera check window and a Wi-Fi flash keep it
// up), nothing going on (talk, speech, a note, a sync, a rest request, a buzz, a reply, a follow-up),
// Bluetooth off, and no touch in the last DOT_NAP_TOUCH_MS. Host-tested (tests/host/test_dot_nap.py).
#include <stdbool.h>
#include <stdint.h>
#define DOT_NAP_MS 2000          // each nap; a pick-up, touch or the rest button ends it at once
#define DOT_NAP_SETTLE_MS 2000
#define DOT_NAP_TOUCH_MS 1000
bool dot_nap_ok(bool dot, bool on_battery, int64_t dot_ms, bool wifi_on, bool ota_pulling, bool idle,
                bool ble_off, int touch_idle_ms);
