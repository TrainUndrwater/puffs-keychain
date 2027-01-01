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
    // them (21 Dec: the Mac off); through the Mac its sideband has them
    void (*event)(const char *json, size_t n);
} live_rtc_events_t;

void live_rtc_ready_tick(void);                     // the main loop: what a boot's first talk would make, in a quiet moment before it
bool live_rtc_open(const live_rtc_events_t *ev);
const char *live_rtc_offer(int wait_ms);            // our SDP, valid until close; NULL if it wasn't ready in time
bool live_rtc_answer(const char *sdp);              // OpenAI's, from the Mac
void live_rtc_mic(const int16_t *mono, size_t n);   // on the capture task: queues it and returns at once
void live_rtc_voiced(bool v);                       // is that speech? (a pause in kept voice is shortened)
// What you said while the link was away (talk_link.h), packets of 20 ms: in all since the talk began, and waiting now
typedef struct { int kept, sent, lost, waiting; } live_rtc_kept_t;
void live_rtc_kept(live_rtc_kept_t *k);
// callsim: made-up packets through the same keeping, with nothing sent anywhere. begin takes the buffer; frame: one of 20 ms; the packets
// that came out in the wrong order so far
void live_rtc_practice_begin(void);
int live_rtc_practice_frame(void);
void live_rtc_practice_end(void);
// What may wait on the data line at once, a ceiling: each 1,172 bytes are a block of slow memory of their own, freed as OpenAI has them.
// 8 KB held no list of Puffs' tools with mail or notes in it (9 to 14 KB, 31 Dec): a talk carried on without the Mac had none of them
#define LIVE_SEND_MAX  (24 * 1024)
#define LIVE_SEND_PART 1172
#define LIVE_SEND_TAKES(n) ((n) + 28 * (((n) + LIVE_SEND_PART - 1) / LIVE_SEND_PART))   // as the library counts an event of n bytes
bool live_rtc_send(const char *json);               // one event to OpenAI on "oai-events"; false: not open (or full)
// A new link inside the same talk: said before the old one's close, the encoder and the kept voice stay through it and the next open.
// mic_end: no next one came (nothing happens otherwise)
void live_rtc_mic_stays(void);
void live_rtc_mic_end(void);
void live_rtc_close(void);
int64_t live_rtc_rx_ms(void);                      // ms since boot of the last sound or event from OpenAI (0: none)                          // everything it took goes back; no events after this returns
