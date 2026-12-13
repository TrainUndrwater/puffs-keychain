// See lockwatch.c (the display lock) and sprites.c (the pal's frame loop). Host-testable part.
#pragma once
#include <stdbool.h>
#define LOCK_FAIR_WAIT_PRIO 7   // above the LVGL task (6) and every task that takes the display lock
static inline bool lock_fair_boost(bool is_main_task, bool in_isr) { return is_main_task && !in_isr; }

// The pal's frame loop: when showing a frame took longer than the pal's frame period it is
// behind. It must not come straight back for the lock (it did: vTaskDelayUntil returns at once
// while behind): it lets one tick pass and counts the period from now, so a frame is skipped
// and the others waiting for the lock get it.
static inline bool pal_frame_behind(bool delayed) { return !delayed; }
