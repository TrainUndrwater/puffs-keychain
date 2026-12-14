// Measurement only (perf work, 13 Dec): a frame meter around any /api/show command, a
// heap report, and a small result list the Mac reads back (GET /api/perf), so a test run
// needs no serial cable. Nothing here runs unless a command asks for it.
#pragma once
#include <stdbool.h>
#include <stddef.h>

void perf_note(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   // one result line (JSON), also logged
// "m:<cmd>" or "m3000:<cmd>": times every frame for 1.5 s (or the given ms) from now.
// Call with the LVGL lock held; false when one is already running.
bool perf_meter_begin(const char *name, int ms);
void perf_meter_cmd_ms(int ms);            // how long the command itself took
void perf_heap_report(const char *label);  // RAM, task stacks and (measure builds) heap per task
void perf_swap_bench(void);                // the cost of the per-flush byte swap
char *perf_take(bool clear);               // the result lines so far (free() it); NULL when none
void perf_serial_start(void);              // the USB command channel (CONFIG_PUFFS_PERF_SERIAL builds; else nothing)
