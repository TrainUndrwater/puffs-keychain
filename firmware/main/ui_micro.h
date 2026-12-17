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
void ui_micro_tap(void);      // a control tap: Click's buzz, its sound half as loud
void ui_micro_tap_everywhere(void);   // every tap on anything that acts clicks (call once, display locked)
void ui_micro_ticks(int n);   // n Clicks (buzz and sound), slowing like a prize wheel: the pals switcher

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
