#pragma once
// PSRAM's last resort (27 Dec 2:17 PM: PSRAM at 9 KB free under Music's Speakers sheet with a face loaded, then a 20 s
// freeze: LVGL retries a layer buffer it can't get, forever, holding the display lock). A MEM_RESCUE_KB block is held
// from boot; any failed allocation of 4 KB or more lets it go at once (the next try finds it) and wakes a small task
// that trims the frame pool and logs it. It is taken again once PSRAM's largest piece has been MEM_RESCUE_RETAKE_KB
// for MEM_RESCUE_HOLD_MS, no call up (mem_rescue_logic.h). A call gives it back for its length (live_start). Cost: MEM_RESCUE_KB of PSRAM while held
#include <stdbool.h>
#include <stddef.h>

#define MEM_RESCUE_KB        64
#define MEM_RESCUE_MIN_B     4096   // smaller failures are probes that fall back (none of them freezes)
#define MEM_RESCUE_RETAKE_KB 256
#define MEM_RESCUE_HOLD_MS   30000   // calm this long first (27 Dec: taken, given, taken: a loop)

void mem_rescue_init(void);   // boot, after the display: takes the block, hooks failed allocations, starts the task
void mem_rescue_give(void);   // a call: the block back to the heap now (taken again after it)
bool mem_rescue_held(void);
