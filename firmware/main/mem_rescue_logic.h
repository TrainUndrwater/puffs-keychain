#pragma once
// When the last-resort block is taken again (27 Dec: "reserve already out" for a whole run of callsims: each failed
// ask reset the 30 s hold, and with the call's buffers kept PSRAM's largest stayed under 256 KB). Taken once the
// largest piece has been MEM_RESCUE_RETAKE_KB or more for MEM_RESCUE_HOLD_MS straight, no failure, call or install
// meanwhile. Pure: tests/host/test_mem_giveback.py
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "mem_rescue.h"

typedef struct { int64_t calm_since; } mem_retake_t;   // calm_since: -1 (or 0 at start) not calm
// held: the block is in; blocked: a call or an install is on, or an allocation failed since the last look
bool mem_retake_due(mem_retake_t *s, int64_t now_ms, bool held, bool blocked, size_t largest);

// What kind of memory a failed ask wanted (28 Dec 19:40:48: 103 failed 8192 B asks, all internal, read as a PSRAM
// rescue): its caps as flags. DMA first (internal DMA RAM), then PSRAM, then internal; none of them (a plain malloc's
// default caps): "any"
enum { MEM_FAIL_INTERNAL, MEM_FAIL_PSRAM, MEM_FAIL_DMA, MEM_FAIL_ANY, MEM_FAIL_KINDS };
int mem_fail_kind(bool dma, bool spiram, bool internal);
const char *mem_fail_name(int kind);
// An ask for internal memory larger than all of it: nothing given back could ever make it fit (29 Dec: a screenshot's
// 434315 B, refused by PSRAM and then by internal memory, gave the reserve and the frame blocks away)
bool mem_fail_hopeless(int kind, size_t size, size_t internal_all);
