// The one place that says whether a request to the Mac lost in a Wi-Fi drop goes out once more (again_logic.h has the lists).
#pragma once
#include <stdbool.h>
#include <stdint.h>

// After a failure, on the task that sent it: waits for Wi-Fi, AGAIN_MS at most, and only for what may be sent again. began: when it was
// first sent (ms since boot). newer: the person tapped something since; that ends the
// wait and this one isn't sent (31 Dec). true: send it once more, then again_said
bool again_due(bool post, const char *path, int64_t began, bool left, int status, bool (*newer)(void));
void again_said(bool post, const char *path, int64_t began, bool left, bool ok);   // its line in battery.log
