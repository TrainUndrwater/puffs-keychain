// Who holds the display lock (13 Dec: three restarts on battery were the main loop waiting
// 20 s for it). Every bsp_display_lock()/unlock() from this app goes through a linker wrap
// (CMakeLists.txt) that notes the task, the time and the caller's address. The LVGL task's own
// hold (inside the adapter) is not a bsp_display_lock call, so "nobody" means the LVGL task.
#pragma once
#include <stddef.h>
#include <stdint.h>
// "'name' for N ms, taken at 0x..." or "no app task (LVGL's own task)", into buf
void lockwatch_describe(char *buf, size_t n);
// the holding task's name (empty: none of ours), how long it has held it, where it took it
void lockwatch_get(char *name, size_t n, uint32_t *held_ms, uintptr_t *pc);
// how many times the calling task holds it now (0: not)
int lockwatch_mine(void);
