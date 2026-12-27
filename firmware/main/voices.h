#pragma once
#include <stdbool.h>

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

// Settings > Voice: "Mac + Anthropic" or "OpenAI" (as the guide says; owner, 21 Dec 12:43 PM), the one main switch. The Mac holds it (POST /model, "model" in /status)
// and runs everything by it; on GPT the talk button starts a live call (live_chat.h). Each side keeps its own voice
bool voices_gpt(void);                // what the Mac last said
void voices_ask_gpt(bool on);         // ask the Mac to change it
const char *voices_gpt_say(void);     // "Switching to OpenAI", or why it didn't, else ""
unsigned voices_gpt_rev(void);        // goes up with any change of these
void voices_gpt_from_mac(bool on);    // each check-in (mac_status.c)
void voices_gpt_tick(void);           // the main task: saves it
void voices_gpt_hello(int i);
#include <stdint.h>
int voices_again_fetch(const char *skip, bool text_only, char *words, int wcap, int *num, int16_t **pcm);   // live_chat         // the GPT voice says hello, from the Mac; not in Silent, one at a time
int voices_hello_pending(void);       // whose hello it is, -1 if none
int voices_hello_phase(void);         // as voices_phase

// Replies always open in chat (owner, 19 Dec 7:51 AM: "we always want that to happen"; the
// Settings switch and its NVS key are gone). A constant, so the old home-bubble branches compile out.
static inline bool voices_chat_replies(void) { return true; }
