// The sound of a live call: straight between the keychain and OpenAI (WebRTC, Opus, encrypted).
// live.c runs the call and knows nothing about the library behind this.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    void (*sound)(const int16_t *mono, size_t n);   // 16 kHz from OpenAI; may come from any task, return at once
    void (*up)(void);                               // sound can flow both ways
    void (*down)(void);                             // the connection is gone for good
} live_rtc_events_t;

bool live_rtc_open(const live_rtc_events_t *ev);
const char *live_rtc_offer(int wait_ms);            // our SDP, valid until close; NULL if it wasn't ready in time
bool live_rtc_answer(const char *sdp);              // OpenAI's, from the Mac
void live_rtc_mic(const int16_t *mono, size_t n);   // on the capture task: queues it and returns at once
void live_rtc_close(void);                          // everything it took goes back; no events after this returns
