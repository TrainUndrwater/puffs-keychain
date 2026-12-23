// Live voice (owner, 21 Dec 2026): talk with GPT-Live and interrupt it any time. The sound goes
// straight to OpenAI (live_rtc.h). The Mac holds the key, starts the call, looks things up and
// watches the month's limit; none of the sound goes through it.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "sdkconfig.h"

typedef enum { LIVE_OFF, LIVE_CONNECTING, LIVE_LISTENING, LIVE_LOOKING, LIVE_ENDED } live_state_t;

bool live_start(const char *voice, const char *from, const char *about);   // from: "talk" or "app", for the log; about: a camera video's id, or NULL
//   // "marin", "gleam" or "meridian"; false if a call is on, Silent is on or memory is short
#if CONFIG_PUFFS_LIVE_VOICE
void live_stop(void);                 // hangs up; returns at once
#else
static inline void live_stop(void) {}
#endif
live_state_t live_state(void);
#if CONFIG_PUFFS_LIVE_VOICE
bool live_busy(void);                 // from the start until everything it used is given back
bool live_solo(void);                 // this call was started by Puffs itself: the Mac was off (live_kit.h)
// A POST to OpenAI with the kept key, the calls' own client (TLS checked against the bundle, never redirected, the
// header line zeroed at once): a drawing uses it too (draw.c). An esp_http_client_handle_t, or NULL
struct esp_http_client;
struct esp_http_client *live_openai_post(const char *url, const char *key, int timeout_ms);
void live_show_card(const char *json);   // any task, in a call: a weather card for Messages (live_card hands it on)
void live_show_text(const char *md);     // any task, in a call: a list for Messages (show_text; live_text hands it on)
#else
static inline bool live_busy(void) { return false; }
static inline bool live_solo(void) { return false; }
#endif
void live_why(char *out, size_t n);   // after LIVE_ENDED: why, in words for the screen ("" if you hung up)
bool live_next(char *out, size_t n, bool *you);   // Messages: every piece of the words, in order; false: none waiting
bool live_hung(void);                             // hung up and the speaker let go: Messages can end the call now
bool live_puffs_level(float *db);                  // Puffs is speaking: how loud (dBFS)
bool live_speaking(void);                          // Puffs is heard now, or was a moment ago
char *live_card(void);
char *live_text(void);    // a list from this call (Markdown, show_text), or NULL; the caller frees it
char *live_draft(void);   // an email draft from this call (To / Subject / body), or NULL; the caller frees it                            // a weather card (JSON) to show, yours to free; NULL: none. Once each
bool live_added(void);                             // the Mac saved something: once each
bool live_proposed(char *id, size_t n, char *plan, size_t pn);   // a watch to confirm (id "": it was answered); once each
bool live_hush(void);                              // Puffs is speaking: silent at once, the call goes on. false: it wasn't speaking
void live_note_cut_in(void);                       // you talked over an answer (for the log)
bool live_words(char *out, size_t n, bool *you);   // the newest line; true if it changed since the last ask
