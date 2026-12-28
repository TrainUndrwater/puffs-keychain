// The face's two frame blocks lent to an app while it covers home (Apple-style memory, 27 Dec): one line per holder
// as it borrows and gives back, "arena: lent to <app> N KB" / "arena: back after N ms (<app>)". Pure (host-tested,
// tests/host/test_arena_lend.py); arena.c wires it to sprites' holders (SPR_LEND_* bits).
#pragma once
#include <stddef.h>
#include <stdint.h>

#define ARENA_ONE 0x10000u   // the one-block lend (a camera alert's still), beside the SPR_LEND_* bits
typedef struct { int64_t since[17]; uint32_t timed; } arena_log_t;
const char *arena_name(unsigned who);
// was/now: the holders before and after `who` asked (on) or gave back; bytes: what the lend frees for the app.
// Writes the line and returns 1 when `who` joined or left, else 0 (asked twice, or a pal not playing lends nothing)
int arena_line(arena_log_t *a, unsigned was, unsigned now, unsigned who, size_t bytes, int64_t now_ms, char *out, size_t n);
