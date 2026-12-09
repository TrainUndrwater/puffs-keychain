#pragma once
#include <stdbool.h>

// Settings > Voices: the Mac's Kokoro voices, picked from the keychain.
void voices_refresh(void);            // fetch the list from the bridge (in the background)
int voices_count(void);               // 0 until the list arrives
const char *voices_name(int i);
int voices_current(void);             // index of the chosen voice, -1 if unknown
void voices_pick(int i);              // choose it; it says hello in that voice
bool voices_busy(void);

// "Show replies in chat": on = answers open Messages (as before); off = the
// pal answers out loud on home and listens for a follow-up (default off)
bool voices_chat_replies(void);
void voices_set_chat_replies(bool on);
