// talk_home_logic.h: talking from home (27 Dec). A mic tap or a talk-button press on home keeps home
// (the face playing) with the clear glass bar and its waveform over it; Messages opens only once your first words are
// recognized (or Puffs has something to show), your blue bubble with them, and the rest of your words go into that
// bubble a few at a time with one light tick per group. No LVGL here: the host tests run it.
#pragma once
#include <stdbool.h>
#include <stddef.h>

// Real words: a letter, a digit, or any non-ASCII character (accents, other scripts). Spaces and punctuation alone
// ("...", " ?") are not words: they never open Messages or start a bubble.
bool tw_has_words(const char *text);

// A partial transcript of yours (the ask path's GET /partial, or a call's words) arrived:
typedef enum {
    TW_IGNORE,     // not now: no turn of yours is listening, no real words, or Messages is shut and stays shut
    TW_FILL,       // Messages is open: the words go into your bubble there
    TW_OPEN_FILL,  // from home, first real words: open Messages, then fill
} tw_step_t;
// listening: your turn is listening; chat_open: Messages shows; open_on_words: this turn came from home by a press
// (a wake word, a home follow-up, hands-free or Tell Puffs keep today's rules) and Messages hasn't opened for it yet
tw_step_t tw_on_partial(bool listening, bool chat_open, bool open_on_words, const char *text);

// A call from home that still waits on home (no words yet): anything of Puffs' to show opens Messages then. Puffs'
// words, a card, a draft, a list, a note, a watch's plan, the say-again line
typedef enum { TW_EV_YOU, TW_EV_PUFFS, TW_EV_EXTRA, TW_EV_AGAIN, TW_EV_SOLO } tw_event_t;
// true: open Messages now. TW_EV_YOU needs real words; TW_EV_SOLO (the Mac can't be reached) never opens it by itself
// (shown once Messages opens for something else)
bool tw_event_opens(tw_event_t ev, const char *text);

// Still on home before any words: the call/ask ends (as leaving Messages does) when home stops being what shows:
// a panel or the drawer, Alerts pulled over home, the screen gone dark
bool tw_home_left(bool on_home, bool chat_open, bool alerts_up, bool screen_dark);

// Your words shown a few at a time. shown/target: the bubble's text and the newest recognized text.
// tw_common: how much of target can stay as it is (target extends shown: all of shown; a revision: up to the last
// whole word both agree on)
size_t tw_common(const char *shown, const char *target);
// The next group: how many more whole words of target to show now (0: not yet). A group every TW_GROUP_MS (two nav
// ticks; past the text tick's own 150 ms gap, so each group can tick), each 1-3 words, more only to stay within
// TW_BEHIND_MS of the finished text. pending: words of target not shown yet; since_ms: since the last group;
// behind_ms: since the newest words came (past TW_BEHIND_MS less a group: all the rest now)
#define TW_GROUP_MS  200
#define TW_BEHIND_MS 600
int tw_group_words(int pending, long long since_ms, long long behind_ms);
// Where target's first n words after byte `from` end (whole words; the end of target if fewer)
size_t tw_words_end(const char *target, size_t from, int n);
int tw_count_words(const char *text, size_t from);

// The text tick (ui_micro_text_tick): at most one every gap_ms, none at night (the quiet hours 9:30 PM-7 AM),
// none with haptics off, none under a finger, none over another buzz
bool tw_tick_ok(long long now_us, long long last_us, int gap_ms, bool night, bool haptics_off, bool finger, bool busy);
