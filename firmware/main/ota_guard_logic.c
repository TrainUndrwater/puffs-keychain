#include "ota_guard_logic.h"

bool ota_guard_restart(int64_t now_ms, int64_t last_up_ms, bool pending, bool wifi_up, bool busy)
{
    if (!pending || wifi_up || busy) return false;   // marked good: never; Wi-Fi up: it'll be marked; busy: wait
    return now_ms - last_up_ms >= OTA_NO_WIFI_MS;
}
