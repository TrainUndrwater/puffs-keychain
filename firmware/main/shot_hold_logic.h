// shot_hold_logic.h: a screenshot holds one frame for the whole shot (27 Dec, a Faces screenshot came out in three
// bands offset at y 180 and 300: the shot is drawn SHOT_PART_ROWS = 60 rows at a time with the screen drawing in between,
// and the Faces preview (sprites_guest) kept playing under SPRITES_HOLD_SHOT, which only home's face obeyed). While the
// hold is on neither the home face nor the Faces preview takes a new frame. The shot re-arms it before every strip; a
// hold not re-armed for SHOT_HOLD_MAX_US ends by itself (a stuck or failed shot never freezes the face), and once cut it
// stays off until the shot lets go, so a shot logs "screenshot: frame held N ms" once. Pure arithmetic: the host test
// compiles this file.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define SHOT_HOLD_MAX_US 3000000

// the hold still stands: asked for, and re-armed within SHOT_HOLD_MAX_US
static inline bool shot_hold_on(bool asked, int64_t armed_us, int64_t now_us)
{
    return asked && armed_us > 0 && now_us - armed_us <= SHOT_HOLD_MAX_US;
}

// a shot's ask to hold (re-armed per strip) is taken unless this shot's hold was already cut by the bound
static inline bool shot_hold_take(bool cut) { return !cut; }
