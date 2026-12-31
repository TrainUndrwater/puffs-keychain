// The big PSRAM blocks handed on, not freed and allocated again (bigbuf_logic.h). Any task.
#pragma once
#include <stddef.h>
#include <stdbool.h>
void *bigbuf_get(size_t n, bool zero);   // 16-byte aligned, PSRAM
void *bigbuf_get_if_room(size_t n, size_t spare);   // as bigbuf_get (not zeroed), only if it fits with spare left: NULL, no failed ask
void bigbuf_put(void *p);                // NULL is fine; a block that isn't one of the pool's is freed
void bigbuf_drop(void *p);               // freed now (the room is wanted at once)
void bigbuf_trim(void);                  // the ones nobody took in BB_HOLD_MS (3 s): freed (a tick calls it)
void bigbuf_trim_all(void);              // all pooled ones freed: before something else needs the room
size_t bigbuf_pooled(void);
size_t bigbuf_cap(const void *p);   // bytes a block from bigbuf_get holds (a frame block: BB_SIZE); 0: a plain allocation
void bigbuf_room(size_t *free_now, size_t *largest);   // PSRAM free and largest block, pooled and free fixed blocks counted in
// Two frame blocks taken once at boot, for good (26 Dec: a clip, the face back, then a 280 KB hole and the next clip
// at 352). The face's two frames on home; the player's pair (a clip, Gallery's moving drawing) when that shows; a
// Gallery picture or a drawing when the face has let go. Any bigbuf_get of a frame's size takes a free one first;
// bigbuf_put / bigbuf_drop give it back, never free it. Nothing else is allocated for them, so nothing lands between.
void bigbuf_fixed_init(void);   // at boot, before the face, while PSRAM is one piece
int bigbuf_fixed_free(void);    // how many of the two a borrower may take now (0 while the face holds or hasn't lent them)
void bigbuf_fixed_on_back(void (*fn)(void));   // called (any task, no lock of ours held) when a frame block comes back that the face is owed
// The face's last picture in the block it lends (bigfix_keep, 31 Dec): said before the block is put back, asked once the lend ends
void bigbuf_face_keep(const void *p);
bool bigbuf_face_kept(const void *p);
void *bigbuf_face_take_kept(const void *p);
void bigbuf_fixed_lend(bool on);   // the face lends its pair (sprites: while any arena_lend holder is on)
void *bigbuf_face_get(size_t n, bool zero, bool pool_ok);   // the face's own frame ask: its pair first, the pool only if pool_ok
// the single kept block's calls (camplay, draw): kept as names, the frame blocks behind them
void bigbuf_reserve_init(void);                         // bigbuf_fixed_init
void *bigbuf_get_pic(size_t n, bool zero);              // bigbuf_get (a free frame block first)
void bigbuf_room_pic(size_t *free_now, size_t *largest);   // bigbuf_room (free frame blocks counted)
bool bigbuf_is_fixed(const void *p);                    // p is one of the two frame blocks
bool bigbuf_reserved_free(void);                        // a frame block is free
