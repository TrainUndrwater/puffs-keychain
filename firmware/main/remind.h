#pragma once
// Reminders and timers kept on Puffs (31 Dec), with the Mac or without. Set by voice (live_tools.c); they live in a file on the SD card
// and go off as an alert of Puffs' own (watch.c), with its chime and buzz. No log line has their words
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
void remind_init(void);                        // once at boot, after the card and watch_init
void remind_tick(void);                        // the main loop's: two loads and back while none waits
int64_t remind_next(void);                     // the next one due (epoch s), 0: none. For deep sleep
// the tool: set, timer, list, cancel, cancel_all; out: for GPT to say. It may wait for the card: not on LVGL's task or the main loop
void remind_tool(const char *act, const char *when, const char *text, char *out, size_t n);
void remind_words(const char *words, char *out, size_t n);   // the same from what they said (a lookup's words)
bool remind_asks(const char *words);           // it's one of ours
bool remind_tap(const char *id, const char *word);   // Done or Snooze under its card in Messages. false: not ours
bool remind_id(const char *id);                // an alert of ours
bool remind_practice(int minutes);             // "remindtest 1": a made-up one that far ahead (to 99); 0: every made-up one goes, its card too
void remind_cards_changed(void);               // any task, never waits: a card was put away
void remind_job(void);                         // the watch worker's: those put away go, and the file is written
