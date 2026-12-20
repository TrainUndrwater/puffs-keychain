// Bluetooth LE nudges from the Mac (owner, 19 Dec 11:30 AM; docs/BLE.md, rules in ble_logic.h).
// Built only with CONFIG_PUFFS_BLE (config/ble.cfg); without it these do nothing.
#pragma once
#include <stdbool.h>
#include "sdkconfig.h"

// CONFIG_PUFFS_BLE only exists when Bluetooth is in the build (it depends on BT_ENABLED)
#if defined(CONFIG_PUFFS_BLE) && CONFIG_PUFFS_BLE
#define PUFFS_BLE_ON 1
#else
#define PUFFS_BLE_ON 0
#endif

// Every power tick (2 s), want = on battery and the screen resting (owner, 19 Dec 12:05 PM): nobody
// is using it then, so the controller's buffers never meet Music, an ask or a camera clip; awake
// or plugged in, Wi-Fi is on anyway. It starts at once and stops (freeing its memory) after 10 s
// unwanted, so a quick glance doesn't tear the link down.
void ble_run(bool want);
// The Mac is linked: connected and its signed hellos arriving (ble_logic.h ble_linked).
bool ble_mac_linked(void);
// A nudge that wants Wi-Fi, taken once: true and its kind (BLE_KIND_*). merged = it came within
// BLE_MERGE_MS of the last one (the window that one opened is still up).
bool ble_take_nudge(int *kind, bool *merged);
// For battery.log and Settings: "off", "advertising", "connected", "linked".
const char *ble_state_name(void);
