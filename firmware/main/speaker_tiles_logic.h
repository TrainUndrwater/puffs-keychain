// speaker_tiles_logic.h: what a touch on a speaker's tile does, and the tiles' order (30 Dec). Pure,
// host-tested (tests/host/test_speaker_tiles.py).
//
// A tap: the room joins the music or leaves it; a room playing something else is taken over instead, never joined. A push
// (docs/PUSH.md) takes over a room that isn't in the music, too; one that is has none. A finger that only rests, scrolls or
// pulls: nothing. One job a touch.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

typedef enum { ST_IN, ST_QUIET, ST_OTHER } st_state_t;   // in the music; nothing plays there; it plays something else. Their order, too
typedef enum { ST_NOTHING, ST_JOIN, ST_TAKE } st_do_t;   // in or out (the "join" and "leave" jobs); that room's group from now on ("select", and the sheet closes)
#define ST_MOVE_PX 8

static inline st_do_t st_tap(st_state_t s, int dx, int dy)   // a short touch let go on it, this far from where it landed
{
    if (abs(dx) > ST_MOVE_PX || abs(dy) > ST_MOVE_PX) return ST_NOTHING;
    return s == ST_OTHER ? ST_TAKE : ST_JOIN;
}

// The tile is that room's volume, too (31 Dec): the first ST_WAY_PX px of a touch say what it is, once. More than 1.5 times as far
// sideways as up or down: the volume. As much up or down: the list scrolls, or the sheet is pulled down. In between: nothing.
#define ST_WAY_PX 10
typedef enum { ST_WAY_OPEN, ST_WAY_VOLUME, ST_WAY_LIST, ST_WAY_NONE } st_way_t;
static inline st_way_t st_way(int dx, int dy)
{
    const int x = abs(dx), y = abs(dy);
    if (x * x + y * y < ST_WAY_PX * ST_WAY_PX) return ST_WAY_OPEN;
    return 2 * x > 3 * y ? ST_WAY_VOLUME : 2 * y > 3 * x ? ST_WAY_LIST : ST_WAY_NONE;
}
// How wide a tile is filled: all of it at the room's own limit (or past it), nothing at 0
static inline int st_fill(int w, int vol, int cap)
{
    const int v = vol < 0 ? 0 : vol > cap ? cap : vol;
    return cap <= 0 ? 0 : w * v / cap;
}

static inline st_state_t st_state_of(bool selected, bool playing, bool tv) { return selected ? ST_IN : playing || tv ? ST_OTHER : ST_QUIET; }
static inline void st_order(const st_state_t *s, int n, int *ord)   // in the music, quiet, playing something else; else as they came
{
    int k = 0;
    for (int w = ST_IN; w <= ST_OTHER; w++) for (int i = 0; i < n; i++) if ((int)s[i] == w) ord[k++] = i;
}
static inline uint32_t st_dark(uint32_t c)   // Music's colour behind the tiles: 55 % of it
{
    return ((c >> 16 & 255) * 55 / 100) << 16 | ((c >> 8 & 255) * 55 / 100) << 8 | (c & 255) * 55 / 100;
}
