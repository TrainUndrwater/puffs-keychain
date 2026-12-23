// Volume on the buttons in Messages (owner's decision card, 21 Dec 2:13 PM, "Volume in Messages, any mode"):
// with Messages on top, a short press of the top (talk) button is one step louder and the bottom (rest) button one
// step quieter; held, a step every HWVOL_REPEAT_MS. Every other screen keeps the buttons as they were, and you talk
// in Messages with its on-screen mic. The decisions, with no hardware or LVGL, so the host tests run them
// (tests/host/test_hw_volume.py); buttons.c feeds them, hw_volume.c acts.
#pragma once
#include <stdbool.h>
#include <stdint.h>

// The level: the Settings > Sound & voice > Volume one (audio_volume, NVS "puffs"/"vol"), its 10 % floor
// (audio.c VOL_MIN: never silent, Silent is the mute) and its top. A press moves it to the next 10 % mark.
#define HWVOL_MIN  10
#define HWVOL_MAX  100
#define HWVOL_STEP 10
// Timing (ms). A press counts after 40 ms down, as the talk button's does; held, the first repeat comes at
// 400 ms (a quick press never gives two) and then one every 250 ms.
#define HWVOL_PRESS_MS        40
#define HWVOL_REPEAT_FIRST_MS 400
#define HWVOL_REPEAT_MS       250
// The top button held this long is the power chip's own long press (AXP2101: hold to power off), never a volume
// ramp: the steps stop and the level goes back to where it was when the press began.
#define HWVOL_POWER_HOLD_MS   3000

// What buttons.c posts as EV_HW_VOL's arg
enum { HWVOL_EV_DONE = 0, HWVOL_EV_UP = 1, HWVOL_EV_DOWN = -1, HWVOL_EV_UNDO = 2 };

typedef enum { MV_NONE = 0, MV_UP, MV_DOWN, MV_DONE, MV_UNDO } mv_act_t;

typedef struct {
    bool prev;      // down at the last look
    bool owned;     // this press is a volume press (it began with Messages on top)
    bool stepped;   // it has moved the level at least once
    bool undone;    // the power hold took it back: nothing more from this press
    int64_t t0;     // when it went down
    int64_t next;   // the next step, ms after t0
} mv_btn_t;
typedef struct { mv_btn_t top, bot; } hwvol_t;

// One look at the buttons (top: the talk button, bottom: the rest button), now in ms. here: Messages is on top
// right now (only read as a press begins: a press keeps the meaning it started with). Returns what to do for
// each button (top's first); *pass_top / *pass_bot: the button's state for the old logic (false while a volume
// press holds it, so it never talks or rests).
void hwvol_poll(hwvol_t *s, bool top, bool bot, bool here, int64_t now, mv_act_t *top_act, mv_act_t *bot_act,
                 bool *pass_top, bool *pass_bot);
// The next level from cur, one step up (dir > 0) or down: the next 10 % mark, within 10-100.
int hwvol_next(int cur, int dir);
