// One-shot micro-animations on screen (person, 17 Dec; timing in micro_anim.h). Each plays once
// on its event and stops; the objects it makes are deleted when it ends. Call with the display
// lock held unless the comment says otherwise.
#pragma once
#include "lvgl.h"
#include <stdbool.h>

// #2: a green circle with a tick and confetti over whatever is showing, centred at (x, y) on the
// screen. Plays Success (only in Silent: with sound on, the voice says it). Takes the lock itself.
void ui_micro_added(int x, int y);

// #3: the object shakes side to side (translate_x), 4 times, decaying. Plays Failure (only in
// Silent: with sound on, the error notes say it). haptic false: shake only.
void ui_micro_shake(lv_obj_t *o, bool haptic);

// #4: the bolt scales in with overshoot and one thin ring ripples out from it (the ring only
// while the bolt's screen is the one showing). No haptic: the caller plays Tap once.
void ui_micro_bolt_pop(lv_obj_t *bolt, uint32_t rgb);

// #5: a Settings switch's knob, drawn here: it stretches mid-travel, overshoots and settles.
// Call once when the switch is made; plays Click on every toggle.
void ui_micro_squish_switch(lv_obj_t *sw);

// a lab preset by name ("Success", "Failure", "Tap", "Click") as the person tuned it; only_silent:
// skip it unless Silent is on (the way the answer buzz works)
void ui_micro_buzz(const char *preset, bool only_silent);
bool ui_micro_tap_quiet(void);
bool ui_micro_hold_card(void);     // THE pop of a push or a hold: the one picked
enum { UI_POP_DOUBLE, UI_POP_HARD, UI_POP_CLICK, UI_POP_TICK, UI_POPS };
int ui_micro_pop(void);            // which is picked (Force > Feel)
void ui_micro_pop_set(int pop);
void ui_micro_pop_keep(void);      // to flash, if it changed
void ui_micro_pop_try(int pop);    // picks it and plays it
void ui_micro_pop_half(void);      // half way to a push: TICK's tick
void ui_micro_pop_lift(void);      // the finger that popped left: CLICK's second half
bool ui_micro_pop_quiet(void);     // haptics off, or quiet hours: no pop is felt
void ui_micro_hold_card_ready(void);   // a moment before: its events read
bool ui_micro_hold_click(void);   // a hold took (the volume ring): one click, unless haptics are off or it's quiet hours   // a tap buzzed in the last 300 ms: nothing else buzzes on top of it
bool ui_micro_hold_buzz(void);   // a held control opened its mode: a firm buzz, quiet hours and Silent too; not with haptics off
void ui_micro_tap(void);      // a control tap: Click's buzz, its sound half as loud
void ui_micro_tap_everywhere(void);   // every tap on anything that acts clicks (call once, display locked)
void ui_micro_ticks(int n);   // n Clicks (buzz and sound), slowing like a prize wheel: the pals switcher
// Every slider clicks like a dial (owner, 17 Dec 1:04 PM, Volume feel B made the standard): one short
// vibrate-only click per 1 % of the slider's range crossed, played UI_DETENT_GAP_MS apart, at most
// UI_DETENT_MAX waiting, and nothing more once the finger lifts. Call begin on press, move on every
// value change, end on release (LVGL task only).
#define UI_DETENT_GAP_MS 26
#define UI_DETENT_MAX 1   // 27 Dec: no backlog: a tick is for the step just crossed, or not at all
typedef struct { int last; } ui_detent_t;   // the 1 % step the last click was for
void ui_detent_begin(ui_detent_t *d, int v, int lo, int hi);
void ui_detent_move(ui_detent_t *d, int v, int lo, int hi);
void ui_detent_end(void);

// ---- action animations (person, 17 Dec: 1, 2, 9, and the E / G icons)
// A red / green answer pill: call once when it's made (word: its label; text: the word itself).
// "Draft reply" gets a small envelope and "Snooze" a small alarm clock left of the word.
void ui_micro_answer_attach(lv_obj_t *btn, bool yes, lv_obj_t *word, const char *text);
// The tap went in: Click, and its animation once (a yes: squish, the word fades, a tick draws, a bounce;
// a no: the same with an X and a small shake-off; the envelope / clock play instead on their pills).
// The action fires at once: only the pill moves, all inside its bounds. Other buttons just click.
void ui_micro_answer_play(lv_obj_t *btn);
// A to-do's Done went in: the to-do (its bubble's label) gets a checkbox that fills green with a tick,
// a line across its text and grey text, all inside its bubble; Success (Silent rule). False if it isn't
// on screen (then nothing plays).
bool ui_micro_todo_done(lv_obj_t *label);

// Text appeared on screen (owner, 17-18 Dec): Puffs' words, your words, errors, all one click path:
// Selection, at most one per 150 ms, never under a finger, and only from the screen that's showing
// (chat_text: the chat's words; false: home's)
bool ui_micro_text_tick(bool chat_text);   // true: it ticked
// The one text tick for every bubble, yours and Puffs', live or Mac (owner, 21 Dec 2:09 PM: "anytime text is shown,
// there's just a vibrate"): call it with a bubble's whole text each time it changes; it ticks when it holds more words
// than *seen did (ui_text_words, host-tested), at most one every TEXT_GAP_MS, the rest let go, never queued
bool ui_micro_text_shown(const char *text, int *seen, bool chat_text);   // true: it ticked
int ui_text_words(const char *text);
void ui_micro_text_stats(unsigned *ticks, unsigned *skipped);   // since the last call; zeroes them
