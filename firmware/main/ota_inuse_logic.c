#include "ota_inuse_logic.h"
#include <stdio.h>

const char *ota_in_use(char *buf, size_t n, int64_t idle_ms, bool screen_awake, bool music_open, bool live_busy,
                       bool talk_busy, bool clip_playing)
{
    if (!buf || !n) return NULL;
    if (live_busy) snprintf(buf, n, "in use: a call");
    else if (talk_busy) snprintf(buf, n, "in use: talking or recording");
    else if (clip_playing) snprintf(buf, n, "in use: a camera clip playing");
    else if (idle_ms >= 0 && idle_ms < OTA_INUSE_TOUCH_MS) snprintf(buf, n, "in use: touched %d s ago", (int)(idle_ms / 1000));
    else if (music_open && screen_awake) snprintf(buf, n, "in use: Music open");
    else return NULL;
    return buf;
}
