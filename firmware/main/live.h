// Live voice (21 Dec 2026): talk with GPT-Live and interrupt it any time. The sound goes
// straight to OpenAI (live_rtc.h). The Mac holds the key, starts the call, looks things up and
// watches the month's limit; none of the sound goes through it.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "sdkconfig.h"

typedef enum { LIVE_OFF, LIVE_CONNECTING, LIVE_LISTENING, LIVE_LOOKING, LIVE_ENDED } live_state_t;

bool live_start(const char *voice, const char *from, const char *about);   // from: "talk" or "app", for the log; about: a camera video's id, or NULL
//   // one of live_app.c's voices; false if a call is on, Silent is on or memory is short
#if CONFIG_PUFFS_LIVE_VOICE
void live_stop(void);                 // hangs up; returns at once
void live_stop_by(const char *who);   // the same, saying what hung up ("the stop square") in the log
bool live_finish(void);               // Stop meaning "I'm done": the mic quiet, what's kept still sent; false: not in a call or already
bool live_finishing(void);
int live_unsent_ms(void);
int live_kept_ms(void);               // kept from the mic and not yet sent, now (ms)             // kept but not yet sent when live_finish came (-1: it didn't)
#else
static inline void live_stop(void) {}
static inline void live_stop_by(const char *who) { (void)who; }
static inline bool live_finish(void) { return false; }
static inline bool live_finishing(void) { return false; }
static inline int live_unsent_ms(void) { return -1; }
static inline int live_kept_ms(void) { return 0; }
#endif
live_state_t live_state(void);
int live_mem_state(void);             // for who may take fast memory: live_state, a practice call counted as live
#if CONFIG_PUFFS_LIVE_VOICE
void live_you_said(char *out, size_t n);   // your latest words, in a call Puffs hears itself; "" with none
unsigned live_your_turn(char *out, size_t n, int64_t *at);   // the same, which turn of yours it is, and when that began (ms up; 0: none)
bool live_busy(void);                 // from the start until everything it used is given back
bool live_sim_start_for(int ms);       // ...held this long, or till live_stop
bool live_sim_start_full(int ms, int leave_kb);   // ...with slow memory taken down to leave_kb meanwhile (0: as it is)
bool live_sim_drop(int s);             // "callsim drop 5": ...with Wi-Fi really off for s seconds in it (talk_link.h)
bool live_sim_dead(int s);             // "callsim dead 2": ...and the talk's link stays dead after it: a new one is made, for real but for OpenAI
bool live_sim_start(void);            // "callsim": a call's memory, silent, no network (false: busy)
bool live_keep_free(void);            // not in a call: the call's kept buffers (~176 KB) back to the heap (true: freed)
bool live_keep_held(void);            // they are still held
void live_keep_tick(void);            // every few s (mem_rescue): the kept buffers back LIVE_KEEP_GRACE_MS after a call
void live_draw_landed(const char *subject, bool ok, bool from_words);   // a drawing landed (or failed for good): in a call, GPT is told (no reply asked)
bool live_on_puffs(void);             // Puffs runs this call: it started it, or carries it on without the Mac
const char *live_about_alert(void);   // the alert this call is about (not a camera video), or ""
bool live_solo(void);                 // this call was started by Puffs itself: the Mac was off (live_kit.h)
// A POST to OpenAI with the kept key, the calls' own client (TLS checked against the bundle, never redirected, the
// header line zeroed at once): a drawing uses it too (draw.c). An esp_http_client_handle_t, or NULL
struct esp_http_client;
// (NULL at the month's limit too, month_logic.h: as when OpenAI can't be reached)
struct esp_http_client *live_openai_post(const char *url, const char *key, int timeout_ms);
void live_door_tick(void);   // the main loop: OpenAI's certificates gone through ahead, in a quiet moment (live_kit_logic.h)
struct esp_http_client *live_openai_step(const char *url, const char *key, int timeout_ms);   // the same, connecting step by step: esp_http_client_open is called again while it says ESP_ERR_HTTP_EAGAIN
void live_place_after(const char *json, bool named_only);   // a place's card, in a call Puffs runs itself: under the words that name it (place_after_logic.h)
void live_show_card(const char *json);   // any task, in a call: a weather card for Messages (live_card hands it on)
void live_show_draft(const char *text);   // any task, in a call: an email draft Puffs saved, whole, for Messages (live_draft)
void live_show_line(const char *text);    // any task, in a call: one line in Messages, whatever GPT says (live_saved)
void live_show_text(const char *md);     // any task, in a call: a list for Messages (show_text; live_text hands it on)
#else
static inline bool live_busy(void) { return false; }
static inline bool live_sim_drop(int s) { (void)s; return false; }
static inline bool live_sim_dead(int s) { (void)s; return false; }
static inline bool live_sim_start(void) { return false; }
static inline bool live_keep_free(void) { return false; }
static inline bool live_keep_held(void) { return false; }
static inline void live_keep_tick(void) {}
static inline void live_draw_landed(const char *subject, bool ok, bool from_words) { (void)subject; (void)ok; (void)from_words; }
static inline bool live_on_puffs(void) { return false; }
static inline bool live_solo(void) { return false; }
static inline void live_you_said(char *out, size_t n) { if (n) out[0] = 0; }
#endif
void live_why(char *out, size_t n);
// the link watch (live_chat): ms since anything came in (the Mac's beat, OpenAI's sound or events; from the start
// when nothing yet), and ending the call for a lost link with its line for the screen
int64_t live_rx_age_ms(void);
void live_link_lost(const char *line);   // after LIVE_ENDED: why, in words for the screen ("" if you hung up)
bool live_answering(void);       // a lookup runs, or GPT's voice is coming in (never the say-again line's)
bool live_again_play(const int16_t *pcm, int n);   // in a call: a say-again line through its speaker; false: an answer is coming
int live_again_said(int n);      // it is over: how much was heard, ms; GPT is told, if all of it was
bool live_again_playing(void);   // (the pcm is held until this is false)
void live_again_stop(void);      // your words came after all
void live_mic_voice(int *voiced_ms, int *quiet_ms, unsigned *utt);   // your utterance now (live_logic live_wave_step)
void live_word_counts(unsigned *you, unsigned *puffs, unsigned *dropped);   // this call: turns heard, pieces let go (counts)
bool live_next(char *out, size_t n, bool *you);   // Messages: every piece of the words, in order; false: none waiting
bool live_hung(void);                             // hung up and the speaker let go: Messages can end the call now
bool live_puffs_level(float *db);                  // Puffs is speaking: how loud (dBFS)
bool live_speaking(void);                          // Puffs is heard now, or was a moment ago
char *live_card(void);
char *live_saved(void);                            // a Tell Puffs note kept: its one line, once (free it)
char *live_text(void);    // a list from this call (Markdown, show_text), or NULL; the caller frees it
char *live_draft(void);   // an email draft from this call (To / Subject / body), or NULL; the caller frees it                            // a weather card (JSON) to show, yours to free; NULL: none. Once each
bool live_added(void);                             // the Mac saved something: once each
bool live_proposed(char *id, size_t n, char *plan, size_t pn);   // a watch to confirm (id "": it was answered); once each
bool live_hush(void);                              // Puffs is speaking: silent at once, the call goes on. false: it wasn't speaking
void live_note_cut_in(void);                       // you talked over an answer (for the log)
bool live_words(char *out, size_t n, bool *you);   // the newest line; true if it changed since the last ask
