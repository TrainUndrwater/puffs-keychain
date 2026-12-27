// The big PSRAM blocks handed on, not freed and allocated again (bigbuf_logic.h). Any task.
#pragma once
#include <stddef.h>
#include <stdbool.h>
void *bigbuf_get(size_t n, bool zero);   // 16-byte aligned, PSRAM
void bigbuf_put(void *p);                // NULL is fine; a block that isn't one of the pool's is freed
void bigbuf_drop(void *p);               // freed now (the room is wanted at once)
void bigbuf_trim(void);                  // the ones nobody took in BB_HOLD_MS (3 s): freed (a tick calls it)
void bigbuf_trim_all(void);              // all pooled ones freed: before something else needs the room
size_t bigbuf_pooled(void);
void bigbuf_room(size_t *free_now, size_t *largest);   // PSRAM free and largest block, pooled blocks counted in
