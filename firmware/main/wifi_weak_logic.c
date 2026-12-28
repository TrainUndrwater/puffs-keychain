#include "wifi_weak_logic.h"

bool wifi_weak_feed(wifi_weak_t *w, int rssi, bool on, int64_t now_ms)
{
    if (!on || rssi == 0 || rssi < -127) { *w = (wifi_weak_t){ 0 }; return false; }   // off by design or no reading
    if (rssi <= WIFI_WEAK_DBM) {
        w->ok_run = 0;
        if (!w->run) w->run_at = now_ms;
        if (w->run < 255) w->run++;
        if (w->run >= WIFI_WEAK_N && now_ms - w->run_at >= WIFI_WEAK_MS) w->weak = true;
    } else {
        w->run = 0;   // a run must be unbroken
        if (rssi >= WIFI_OK_DBM) { if (w->ok_run < 255) w->ok_run++; }
        else w->ok_run = 0;
        if (w->ok_run >= WIFI_OK_N) w->weak = false;
    }
    return w->weak;
}

bool wifi_weak_pill(const wifi_weak_t *w, bool other_shown, bool mac_down)
{
    return w->weak && !other_shown && !mac_down;
}
