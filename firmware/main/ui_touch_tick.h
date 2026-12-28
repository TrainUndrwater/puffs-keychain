// Finger-watching timers (the shared pull down, Sheets' pull, the pagers) at 10 ms only while a finger is down
// (coordinator's backlog, 24 Dec: three or more 10 ms LVGL timers ran all day, each a wake of the LVGL task with
// nothing to do). Each tick calls ui_touch_tick_idle(t) once it has handled the lift; the timer pauses, and the
// pointer's next press resumes every one at once (its read callback, wrapped: the press reaches them on that tick).
#pragma once
#include "lvgl.h"
lv_timer_t *ui_touch_tick_create(lv_timer_cb_t cb, void *user_data);   // 10 ms, paused while nothing touches
void ui_touch_tick_idle(lv_timer_t *t);                                 // the finger is up and handled: pause
void ui_touch_tick_wake(void);   // a press made up in front of the real read (test.c's strokes): resume them
unsigned ui_touch_tick_running(void);                                   // (tests and logs) how many are running
