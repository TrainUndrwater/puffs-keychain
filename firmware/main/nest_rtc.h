// One keyframe from a Nest camera's live view (WebRTC, watching only), for the alerts Puffs makes itself while the Mac
// is off. Espressif's esp_peer, as live_rtc.c; never at the same time as a call.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    bool (*trade)(const char *offer, char *answer, size_t n, void *ctx);   // our offer to Google, its answer back
    bool (*stop)(void);                                                    // true: give up now (a call wants the room)
    void *ctx;
} nest_rtc_ask_t;
typedef struct { int offer_ms, google_ms, up_ms, key_ms; const char *why; } nest_rtc_log_t;

// The keyframe's bytes with start codes, from PSRAM: yours to heap_caps_free. NULL: none (log->why)
uint8_t *nest_rtc_key(const nest_rtc_ask_t *ask, size_t *n, nest_rtc_log_t *log);
