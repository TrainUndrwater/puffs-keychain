// One lend API for the face's two frame blocks (Apple-style memory, 27 Dec): an app covering home borrows them while
// it's open (Music, a camera clip, Gallery; the drawer, an install, the icons) and they're the face's again on close.
// While lent the face holds the frame it shows (one block lent) or lets both go behind the app. Callers hold the
// display lock (as sprites_release_frames_for). Logged: "arena: lent to <app> N KB" / "arena: back after N ms".
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "sprites.h"   // SPR_LEND_*
void arena_lend(unsigned who, bool on);       // sprites_release_frames_for(who, on), logged
bool arena_lend_one(bool on, size_t need);    // sprites_lend_one: one block for a still, the face on its frame; logged
