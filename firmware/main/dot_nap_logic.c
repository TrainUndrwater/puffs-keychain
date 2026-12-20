// dot_nap_logic.c: when the green dot may light-sleep (the header, dot_nap_logic.h, says why)
#include "dot_nap_logic.h"

bool dot_nap_ok(bool dot, bool on_battery, int64_t dot_ms, bool wifi_on, bool ota_pulling, bool idle,
                bool ble_off, int touch_idle_ms)
{
    return dot && on_battery && dot_ms >= DOT_NAP_SETTLE_MS && !wifi_on && !ota_pulling && idle && ble_off &&
           touch_idle_ms >= DOT_NAP_TOUCH_MS;
}
