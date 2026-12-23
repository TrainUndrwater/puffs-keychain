// saved_tick_logic.h: when the saved tick (saved_tick.c) may show. Pure, host-tested.
#pragma once
#include <stdbool.h>

#define TICK_SHOW_MS   1000   // about a second (owner, 22 Dec 3:42 PM)
#define TICK_WAIT_MS   15000  // a save waits this long for the turn's voice to end, then it's dropped

typedef enum { TICK_WAIT, TICK_SHOW, TICK_DROP } tick_act_t;
typedef struct {
    int age_ms;      // since the Mac confirmed the save
    bool awake;      // the screen is on and not resting (never woken for it)
    bool quiet;      // the quiet hours (9:30 PM to 7 AM)
    bool talking;    // a turn: the voice strip, its answer still playing
    bool call;       // a live call: its audio is never interrupted
} tick_when_t;
tick_act_t saved_tick_when(const tick_when_t *w);
