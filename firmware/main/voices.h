#pragma once
#include <stdbool.h>
#include <stddef.h>

// Settings > Voices: the Mac's Kokoro voices, picked from the keychain.
void voices_refresh(void);            // fetch the list from the bridge (in the background)
int voices_count(void);               // 0 until the list arrives
const char *voices_name(int i);
int voices_current(void);             // index of the chosen voice, -1 if unknown
void voices_pick(int i);              // choose it; it says hello in that voice
bool voices_busy(void);
int voices_shown_current(void);       // the check: a voice being picked shows at once
int voices_pending(void);             // the voice being picked, -1 if none
int voices_phase(void);               // 0 nothing, 1 loading its hello, 2 saying it
const char *voices_failed(void);      // "Couldn't load X" for 2 s after a failed pick, else ""

// Settings > AI: "Mac + Anthropic" or "OpenAI", the one main switch. Puffs' own setting (31 Dec), kept in NVS; the Mac is told
// (POST /model) when "model" in its /status says otherwise, and runs everything by it. On GPT the talk button starts a live
// call (live_chat.h). With the Mac off: on GPT a call with Puffs' own key, on Claude an ask isn't sent ("your Mac is asleep")
bool voices_gpt(void);                // what the Mac last said
void voices_ask_gpt(bool on);         // ask the Mac to change it
const char *voices_gpt_say(void);     // "Switching to OpenAI", or why it didn't, else ""
unsigned voices_gpt_rev(void);        // goes up with any change of these
void voices_gpt_from_mac(bool on);    // each check-in (mac_status.c)
void voices_gpt_picked(int id, const char *use);   // the person's pick in the Mac's app, from a check-in: each id once
void voices_gpt_report(char *url, size_t n);       // adds the choice and the last such pick taken to a check-in's address
void voices_gpt_load(void);           // once at boot, from a task with an internal stack
void voices_gpt_tick(void);           // the main task: saves it once nothing moves on screen, hands it to the Mac
void voices_gpt_hello(int i);         // the GPT voice says hello, from the card or the Mac; not in Silent, one at a time
#include <stdint.h>
int voices_again_fetch(const char *skip, bool text_only, char *words, int wcap, int *num, int16_t **pcm);   // live_chat: from the card or the Mac
void voices_again_done(const int16_t *pcm);   // it was played (or let go): one the card doesn't have yet is kept. Then the caller frees it
int voices_hello_pending(void);       // whose hello it is, -1 if none
int voices_hello_phase(void);         // as voices_phase

// Replies always open in chat (19 Dec: always; the
// Settings switch and its NVS key are gone). A constant, so the old home-bubble branches compile out.
static inline bool voices_chat_replies(void) { return true; }
