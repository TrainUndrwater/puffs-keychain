// speaker_tiles.h: the Speakers sheet, a tile a room (speaker_tiles_logic.h). It knows no speakers: it shows the rooms it is given
// and says what was asked for (a room in or out, taken over, a volume), so a made-up list shows and scrolls it with nothing behind it. LVGL's lock held for all of it
#pragma once
#include "lvgl.h"
#include "speaker_tiles_logic.h"

#define ST_ROOMS 10
typedef struct {
    char name[40], line[48];                   // line: only for ST_OTHER, under its name
    st_state_t state;
    bool tv;
    int vol, cap;                              // in the music: its volume and its own limit
    bool guess;                                // it hasn't told its volume yet: shown at vol, not to be moved
} st_room_t;
typedef struct {
    bool (*join)(const char *name, bool in);   // a tap: is it in the music now? (the last room stays, and pauses)
    void (*take)(const char *name);            // the sheet is on its way out
    // a finger moves a volume: every 10 ms while it is held, once more with last as it lets go. room "": all in the music, by the
    // group's number. from: what it was at as the finger took it
    void (*vol)(const char *room, int v, int from, bool last);
} st_ask_t;
void speaker_tiles_open(lv_obj_t *over, const uint32_t col[3], const st_room_t *r, int n, const st_ask_t *ask);   // up over it, in this order
void speaker_tiles_cost(int without);   // a test's: bits 1 words, 2 fills, 4 the colours behind
void speaker_tiles_set(const st_room_t *r, int n);   // while it's open: each room's look, in place; never another order
void speaker_tiles_group(int vol, int cap);          // the bar at the top: the ring's number and its full point; vol -1: not known
void speaker_tiles_close(bool slide);
bool speaker_tiles_up(void);                         // from its first step up to the one that takes it off the glass
