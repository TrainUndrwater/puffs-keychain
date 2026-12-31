// chores.h: what Puffs fetches for later (the sign-ins, today's calendar, a map, Sonos' first pass). All of it starts at boot or on a
// timer and nobody waits for it: only once Puffs has been still for a while, never in a talk or while a sheet, a spring or a finger
// moves (a card or TLS read then holds a frame up), and one after the other (31 Dec)
#pragma once
#include <stdbool.h>
#define CHORE_STILL_MS 20000
bool chore_begin(void);   // false: not now. True: it's yours until chore_end, from any task. Takes the display lock: ask with no lock held
bool chore_begin_after(int still_ms);   // the same, for one that is waited for
void chore_end(void);
