#include "cam_alert_logic.h"
#include <ctype.h>
#include <string.h>

bool cam_alert_may_show(bool awake, bool home, bool busy, bool music, bool panel)
{
    return awake && home && !busy && !music && !panel;
}

bool cam_alert_id_ok(const char *id)
{
    size_t len = id ? strlen(id) : 0;
    if (len == 0 || len > 20) return false;
    for (size_t i = 0; i < len; i++)
        if (!isalnum((unsigned char)id[i])) return false;
    return true;
}

bool cam_alert_parse(const char *what, char *id, size_t n)
{
    if (!what || !id || n < 2 || strncmp(what, "camera ", 7)) return false;
    const char *s = what + 7;
    if (!cam_alert_id_ok(s) || strlen(s) >= n) return false;
    memcpy(id, s, strlen(s) + 1);
    return true;
}

bool cam_quiet_hours(bool clock_set, int hour, int min)
{
    if (!clock_set) return true;   // unknown time: the safe side
    int m = hour * 60 + min;
    return m >= CAM_QUIET_FROM || m < CAM_QUIET_TO;
}

cam_wifi_t cam_rest_wifi(bool on_battery, int stage, bool quiet, bool wifi_off_rest)
{
    if (!on_battery || stage == CAM_STAGE_AWAKE) return CAM_WIFI_ON;
    if (quiet) return CAM_WIFI_OFF;
    if (stage == CAM_STAGE_ZZZ && !wifi_off_rest) return CAM_WIFI_ON;
    return CAM_WIFI_CHECK;
}

int cam_alert_ring_deg(int64_t shown_ms, int total_ms)
{
    if (total_ms <= 0 || shown_ms >= total_ms) return 0;
    if (shown_ms <= 0) return 360;
    return (int)((int64_t)360 * (total_ms - shown_ms) / total_ms);
}

cam_pending_t cam_alert_pending(bool awake, bool on_battery, bool wake_asked, int64_t age_ms)
{
    if (awake) return CAM_TRY;
    if (!wake_asked) return CAM_WAKE;   // on battery too (owner, 18 Dec 8:47 AM)
    if (age_ms <= CAM_ALERT_WAIT_MS) return CAM_WAIT;
    // asked to wake and it didn't: the card only (on battery: still shows if you wake it soon)
    return on_battery && age_ms <= CAM_ALERT_LATE_MS ? CAM_WAIT : CAM_DROP;
}

bool camplay_idle_release_due(bool clip_on, long long idle_ms)
{
    return !clip_on && idle_ms >= CAMPLAY_IDLE_MS;
}

const char *camcard_ready_word(float shown, bool hidden)
{
    if (hidden || shown <= 0.0f) return "ready before Messages showed";
    if (shown < 1.0f) return "Messages sliding in (the card may have been dark)";
    return "Messages already open (the card was dark till now)";
}
