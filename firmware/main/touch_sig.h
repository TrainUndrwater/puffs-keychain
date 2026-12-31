// touch_sig.h: see touch_sig_logic.h. A look at the touch chip's signal map: only from Force's Signal test, or asked by the Mac
#pragma once
#include <stdbool.h>
#include "touch_sig_logic.h"
enum { TSIG_OFF, TSIG_STARTING, TSIG_WAIT, TSIG_ON, TSIG_LIFT, TSIG_AGAIN, TSIG_DONE, TSIG_FAILED };   // where a test is; AGAIN: the finger left too soon, that press is asked for once more
enum { TSIG_LIGHT, TSIG_NORMAL, TSIG_HARD, TSIG_HARDER, TSIG_HARDER2, TSIG_ROLL, TSIG_KINDS };   // a press; HARDER (twice): normal, then harder without lifting; ROLL: the finger rolls, no push
#define TSIG_HARDER_MS 1000      // when that one is asked to press harder
typedef struct { int state, press, ms; tsig_mark_t mark; int each[TSIG_KINDS]; unsigned n; } tsig_now_t;   // ms: since it landed; each: its middle total
bool tsig_look(void);            // no finger: both maps, to /puffs/sig.log. Any task; false: one runs, or no room
bool tsig_test(bool edge);       // in the middle: every press; near an edge: the first three. LVGL's task
typedef struct { int state, climb, signal, shift; unsigned press, pops, quiet; int marked; bool popped; int total, level, ms, rests; tm_ask_t asks; int why; } tsig_try_t;   // climb: how close to a pop, thousandths; signal: its climb, thousandths; shift: the finger's, tenths of a px; press: how many landed; marked: they said what the last one was, 1 a push, 2 not one; popped: whether it did; total: how many were ever marked. level: the signal now; ms: since it landed; rests: pm_rests. Teach: asks: what's asked for; why: TM_AGAIN, the last one wasn't it
bool tsig_try(void);              // Force's Practice, till tsig_stop, a swipe or TSIG_TRY_IDLE_MS with no finger: then TSIG_DONE. LVGL's task
bool tsig_teach(void);            // Force's Teach: 40 presses, their whole maps to /puffs/maps; till they're done, tsig_stop, two swipes in a row or that long with no finger. The next goes on where it was
tsig_try_t tsig_trying(void);
void tsig_rule_take(const char *two);   // the rule's numbers, from the Mac: out of range is refused. Never LVGL's task (the card)
#define TSIG_TRY_IDLE_MS 20000   // the glass can't wake or leave anything meanwhile: never for long with nobody there
// A finger that already rests on a screen (press_force.c is the one that asks). While it's looked at, and till the glass has it
// again, LVGL is told it's still down where it was (ui_fps.c): nothing on the screen sees a let-go that wasn't
typedef struct { unsigned nth; int why, ms, near, signal, rests; bool back; } tsig_press_t;   // why: PF_*; signal: the finger's now, 0: not read yet; rests: pm_rests, as last read; back: the chip is in its normal mode again
bool tsig_press(int ms_down, int x, int y);   // LVGL's task, never waits; false: something else has the chip, or no room
void tsig_press_stop(void);                   // back to normal now
void tsig_press_pop(void (*pop)(void));         // called by the chip's task the moment a press is a push, before anyone else hears of it
tsig_press_t tsig_pressing(void);
void tsig_press_was(const char *what);        // what became of it, for the record: "push", "held", "slip" (opened and left at once), "none"
int tsig_press_says(bool real, int *x, int *y);   // each read of the glass (ui_fps.c): 1 down (there), 0 up, -1: as the chip says; real: what that is, if it was asked
bool tsig_press_dead(void);                   // LVGL's task: it never came back, and was made to
void tsig_tidy(void);            // once, at boot: a last run's file far bigger than one can be is emptied
void tsig_stop(void);            // at once back to normal (Force closed)
bool tsig_on(void);              // the chip is away from its normal work: no touch is read (ui_fps.c)
int tsig_ask_glass(void);       // TG_*: whether the chip itself has a finger now, in its normal mode. LVGL's task
tsig_now_t tsig_now(void);
