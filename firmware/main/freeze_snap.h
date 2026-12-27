#pragma once
// The freeze guard's snapshot
// : for the tasks that matter, their state and where each was (the PC and three callers), kept
// in RTC memory over the restart and written to events.log on the next boot. RTC only: no internal RAM.
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define FREEZE_SNAP_TASKS 8
#define FREEZE_SNAP_PCS 4

// the stall check, right before its restart (esp_timer task): never blocks, never allocates
void freeze_snap_take(uint32_t lvgl_frames_while_stuck);
// the next boot: one events.log line per task, then forgotten. Calls put(line) for each
void freeze_snap_report(void (*put)(const char *line));

// host-testable: the line for one task ("lvgl B 0x42001234 < 0x42005678 ...")
int freeze_snap_line(char *out, size_t n, const char *name, char state, const uint32_t *pcs, int npcs);
// which tasks: the display's, its draw thread, the main loop, and the workers that take the display lock
extern const char *const FREEZE_SNAP_NAMES[FREEZE_SNAP_TASKS];
