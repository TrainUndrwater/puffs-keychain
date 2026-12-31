#pragma once
// The filler, the piece and the filler's return as one step under the heap's lock (28 Dec: they were three asks, and
// for a few microseconds nearly all of PSRAM's big block was out: another task's ask could fail then, and the lowest
// free read 8 KB in a call that had 800). The other core's asks wait those microseconds instead.
// Host: tests/host/test_psram_top_take.py, on the real heap
#include <stdbool.h>
#include <stdint.h>
#include "multi_heap.h"
#include "psram_top_logic.h"
void *psram_top_take(multi_heap_handle_t h, uintptr_t at, const psram_top_plan_t *plan, size_t n);   // NULL: not there
