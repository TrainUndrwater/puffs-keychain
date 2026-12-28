// upload_guard_logic.h: a face upload gives way to the owner (27 Dec 9:15: a PUT held the home face still for
// about a minute while the owner used Puffs). A PUT /api/sprites/... or a retire is refused with 409 "in use: ..."
// when Puffs was touched (or a button, the dock or a call, owner_guard.c) in the last UPLOAD_GUARD_MS, and a PUT
// stops between receive blocks when a touch comes mid-file. tools/puffs_upload_pals.py waits and resumes at that
// file. Pure logic, host-tested (tests/host/test_upload_gives_way.py).
#pragma once
#include <stddef.h>
#include <stdint.h>

#define UPLOAD_GUARD_MS (3 * 60 * 1000)

// NULL: free. Else buf with the reason ("in use: touched 40 s ago"). last_ms: the owner's last moment (0: none yet);
// what: "touch" or owner_mark's word ("button", "dock", "call").
const char *upload_in_use(char *buf, size_t n, int64_t now_ms, int64_t last_ms, const char *what);
