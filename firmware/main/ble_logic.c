// Bluetooth LE nudges: the pure rules (ble_logic.h). No ESP-IDF here: tests/host/test_ble.py runs it.
#include "ble_logic.h"

ble_verdict_t ble_nudge_accept(ble_state_t *st, const uint8_t *frame, size_t len, bool tag_ok,
                               int64_t now_ms, int64_t unix_now, int *kind)
{
    if (kind) *kind = 0;
    if (!st || !frame || len != BLE_NUDGE_LEN || !tag_ok) return BLE_BAD;
    if (frame[0] != 1 || frame[1] < BLE_KIND_HELLO || frame[1] > BLE_KIND_MAX) return BLE_BAD;
    for (int i = 6; i < BLE_NUDGE_SIGNED; i++)
        if (frame[i]) return BLE_BAD;
    uint32_t seq = (uint32_t)frame[2] | (uint32_t)frame[3] << 8 | (uint32_t)frame[4] << 16 | (uint32_t)frame[5] << 24;
    if (seq <= st->last_seq) return BLE_OLD;
    if (unix_now > 0) {
        // seq is the Mac's clock in 1/10 s, kept to 32 bits: compare in that ring
        uint32_t ours = (uint32_t)(unix_now * 10);
        int64_t off = (int64_t)(int32_t)(seq - ours);
        if (off > BLE_CLOCK_SLACK_S * 10LL || off < -BLE_CLOCK_SLACK_S * 10LL) return BLE_OLD;
    }
    st->last_seq = seq;
    st->last_hello_ms = now_ms ? now_ms : 1;
    if (kind) *kind = frame[1];
    if (frame[1] == BLE_KIND_HELLO) return BLE_HELLO;
    if (st->last_wake_ms && now_ms - st->last_wake_ms < BLE_MERGE_MS) return BLE_MERGED;
    st->last_wake_ms = now_ms ? now_ms : 1;
    return BLE_WAKE;
}

bool ble_linked(const ble_state_t *st, bool connected, int64_t now_ms)
{
    return st && connected && st->last_hello_ms && now_ms - st->last_hello_ms < BLE_HELLO_FRESH_MS;
}

void ble_new_link(ble_state_t *st)
{
    if (st) st->last_hello_ms = 0;
}

cam_wifi_t ble_rest_wifi(cam_wifi_t base, bool on_battery, int stage, bool linked)
{
    if (!linked || !on_battery || stage == CAM_STAGE_AWAKE || base == CAM_WIFI_OFF || base == CAM_WIFI_NIGHT) return base;
    return CAM_WIFI_CHECK;   // the Z's and the dot: off, up for a nudge
}

int64_t ble_check_every_ms(bool linked, int64_t plain_ms)
{
    return linked ? BLE_SAFETY_MS : plain_ms;
}

const char *ble_kind_name(int kind)
{
    switch (kind) {
    case BLE_KIND_HELLO: return "hello";
    case BLE_KIND_CAMERA: return "camera";
    case BLE_KIND_ALERT: return "alert";
    case BLE_KIND_BUILD: return "build";
    case BLE_KIND_DONE: return "done";
    case BLE_KIND_CHECK: return "check";
    default: return "?";
    }
}
