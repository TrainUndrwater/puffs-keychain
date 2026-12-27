// One "mem" line: internal free/low/largest, PSRAM free/largest, and the big-block pool's held bytes when the
// build has the pool
// Any task; once per step, never per frame.
#pragma once
void mem_note(const char *where);
