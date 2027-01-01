#pragma once
// How bright the sleeping clock is (31 Dec): two levels of its own, by day (sunrise to sunset) and by night. Nothing else moves
// them: not the slider, not what is learned from it (bright_learn.h), and they never feed those. Set from the Mac alone, kept here:
//   /api/show "sleepbright day 15", "sleepbright night 5"   (REST_PCT_MIN to REST_PCT_MAX; anything else is refused)
#include <stdbool.h>
#define REST_LEVEL_CMD "sleepbright "
void rest_level_load(void);              // once at boot, from a task with an internal stack
int  rest_level_pct(bool day);           // any task
bool rest_level_cmd(const char *what);   // "day 15"; any task, nothing written here. False: refused
bool rest_level_saving(void);            // a new one isn't kept yet: LVGL's task has to run
void rest_level_save(void);              // display lock held: has LVGL's own task write it
