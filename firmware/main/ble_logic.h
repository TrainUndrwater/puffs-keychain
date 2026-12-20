// Bluetooth LE nudges (owner, 19 Dec 11:30 AM, docs/BLE.md): the pure rules, compiled on the host too.
//
// On battery the keychain keeps one idle Bluetooth link to the Mac (PuffsBar is the other end).
// The Mac writes a 20-byte nudge when something is waiting (a camera event, an alert, a build, a
// finished job); the keychain turns Wi-Fi on only then and fetches it over its usual signed,
// sealed requests. A nudge carries no content, so the link needs no pairing; it is signed so a
// stranger can't keep the Wi-Fi on, and the link only counts while the Mac's signed hellos arrive.
//
//   [0] version 1   [1] kind   [2..5] seq, little-endian (the Mac's clock in 1/10 s)
//   [6..11] zero    [12..19] tag = HMAC-SHA-256(k_ble, bytes 0..11), first 8 bytes
//   k_ble = HMAC-SHA-256(home key as its 64 hex characters, "puffs-ble-v1")
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "cam_alert_logic.h"

#define BLE_NUDGE_LEN    20
#define BLE_NUDGE_SIGNED 12
#define BLE_NUDGE_TAG     8
#define BLE_KEY_LABEL "puffs-ble-v1"

enum {
    BLE_KIND_HELLO = 1,   // "the Mac is here": keeps the link counted, no Wi-Fi
    BLE_KIND_CAMERA,      // a camera event (watch_camera_check)
    BLE_KIND_ALERT,       // a new alert in the stack (the /watch list)
    BLE_KIND_BUILD,       // a build waiting to be flashed over Wi-Fi (the /status offer)
    BLE_KIND_DONE,        // a Mac job finished (the /status check-in)
    BLE_KIND_CHECK,       // anything else: one ordinary check
    BLE_KIND_MAX = BLE_KIND_CHECK,
};

// The link counts as the Mac only while signed hellos keep coming (PuffsBar sends one on connect
// and every 5 minutes); anyone else who connects is dropped after BLE_STRANGER_MS without one.
#define BLE_HELLO_FRESH_MS (15 * 60 * 1000)
#define BLE_STRANGER_MS    10000
// A nudge's seq is the Mac's clock: once the keychain's clock is set, one this far off is refused
// (an old nudge played back again).
#define BLE_CLOCK_SLACK_S  600
// Nudges this close together share one Wi-Fi window (a burst of camera frames is one check).
#define BLE_MERGE_MS       5000
// Resting with the link up, Wi-Fi still checks this often in case a nudge was missed.
#define BLE_SAFETY_MS      (30 * 60 * 1000)

typedef struct {
    uint32_t last_seq;
    int64_t last_wake_ms;   // 0 = none yet
    int64_t last_hello_ms;  // the last valid nudge of any kind; 0 = none on this link
} ble_state_t;

typedef enum { BLE_BAD = 0, BLE_OLD, BLE_HELLO, BLE_MERGED, BLE_WAKE } ble_verdict_t;

// One written frame. tag_ok: the caller's HMAC check of bytes 12..19 (ble.c, mbedTLS).
// unix_now: the keychain's clock in seconds, or 0 when not set. kind gets the frame's kind.
ble_verdict_t ble_nudge_accept(ble_state_t *st, const uint8_t *frame, size_t len, bool tag_ok,
                               int64_t now_ms, int64_t unix_now, int *kind);
// The link is the Mac: connected and a valid nudge within BLE_HELLO_FRESH_MS.
bool ble_linked(const ble_state_t *st, bool connected, int64_t now_ms);
// A new connection forgets the last one's hello (a stranger can't ride on it).
void ble_new_link(ble_state_t *st);
// Wi-Fi while resting with the link (19 Dec): on battery, the Z's and the dot keep Wi-Fi off while
// the Mac is linked and turn it on only for a nudge (plus BLE_SAFETY_MS checks). Awake, plugged in
// and quiet hours are exactly cam_rest_wifi; no link is exactly cam_rest_wifi.
cam_wifi_t ble_rest_wifi(cam_wifi_t base, bool on_battery, int stage, bool linked);
// How often a resting keychain checks without a nudge.
int64_t ble_check_every_ms(bool linked, int64_t plain_ms);
// The words for battery.log ("camera", "alert", ...).
const char *ble_kind_name(int kind);
