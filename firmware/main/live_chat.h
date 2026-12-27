// The talk button with Settings > Sound & voice > Voice > GPT on: a live call (live.h) shown in Messages.
// Your words and Puffs' come in as bubbles that grow, and are kept in the history like any other turn.
// A press while Puffs speaks interrupts it; any other press, leaving Messages, Silent or a quiet minute ends it.
#pragma once
#include <stdbool.h>
#include "sdkconfig.h"
#if CONFIG_PUFFS_LIVE_VOICE
bool live_chat_press(const char *from);     // a talk press (main task): true if a call took it, false: ask the usual way
bool live_chat_stop(const char *who);   // Stop: sends your unanswered words and waits for the answer (true), else hangs up
void live_chat_again(void);     // a press during a call: Puffs stops talking if it is, else the call ends
bool live_chat_tap(const char *id, const char *word);   // a button in Messages during a call: true, it is dealt with
bool live_chat_on(void);        // from the press until its last words are in Messages
bool live_chat_listening(void); // it hears you now
void live_chat_tick(void);      // main loop, no display lock
#else
static inline bool live_chat_press(const char *from) { (void)from; return false; }
static inline bool live_chat_stop(const char *who) { (void)who; return false; }
static inline void live_chat_again(void) {}
static inline bool live_chat_tap(const char *id, const char *word) { (void)id; (void)word; return false; }
static inline bool live_chat_on(void) { return false; }
static inline bool live_chat_listening(void) { return false; }
static inline void live_chat_tick(void) {}
#endif
