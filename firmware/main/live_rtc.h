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
    // OpenAI's events on "oai-events", JSON ending in 0 (may be NULL). Only a call Puffs starts by itself reads
    // them (owner, 21 Dec 6:59 PM: the Mac off); through the Mac its sideband has them
    void (*event)(const char *json, size_t n);
} live_rtc_events_t;

bool live_rtc_open(const live_rtc_events_t *ev);
const char *live_rtc_offer(int wait_ms);            // our SDP, valid until close; NULL if it wasn't ready in time
bool live_rtc_answer(const char *sdp);              // OpenAI's, from the Mac
void live_rtc_mic(const int16_t *mono, size_t n);   // on the capture task: queues it and returns at once
bool live_rtc_send(const char *json);               // one event to OpenAI on "oai-events"; false: not open (or full)
void live_rtc_close(void);
int64_t live_rtc_rx_ms(void);                      // ms since boot of the last sound or event from OpenAI (0: none)                          // everything it took goes back; no events after this returns
