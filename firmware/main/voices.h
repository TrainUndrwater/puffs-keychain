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

// Replies always open in chat (owner, 19 Dec 7:51 AM: "we always want that to happen"; the
// Settings switch and its NVS key are gone). A constant, so the old home-bubble branches compile out.
static inline bool voices_chat_replies(void) { return true; }
