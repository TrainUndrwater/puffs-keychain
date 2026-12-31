// status_bubble_logic.h: the button at the top of Music, and only there (29 Dec): how big it is, and what fits in it. Pure, host-tested (test_status_bubble.py).
//
// It hugs what it says. Its top edge never moves (30 Dec): with something going on it grows downward, and the speakers, one line, slide down a row to make room for it.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "ui_status_logic.h"   // ui_bar_t

#define SB_C       233            // its middle is the glass's
#define SB_TOP     48             // (the cover begins at 110)
#define SB_ICON    24             // the round icon
#define SB_GAP     8              // ... and before its words
#define SB_ROOM_GAP 7             // between the speaker, the names and the chevron
#define SB_LINE    25             // a line's height
typedef struct { int h, round, left, right, most; } sb_size_t;   // most: its width, all in all
extern const sb_size_t SB_ALONE, SB_SAID;   // the speakers alone; something going on over them
#define SB_SAY_AT   16            // the lines' middles, under the top edge: what's going on ...
#define SB_ROOMS_AT 39            // ... the speakers under it,
#define SB_ALONE_AT 15            // or alone, in its place

int sb_mid(int a, int b, int v);                         // v thousandths of the way from a to b
int sb_grown(int h);                                     // how far it has grown at this height, 0..1000
bool sb_inside(int w, int h, int round, int x, int y);   // a pixel of a w x h box is in its rounded shape
bool sb_takes(int w, int h, int round, int x, int y);    // ... a finger there is its own: both rows' room, also with one row

uint32_t sb_colour(ui_bar_t what);                       // the round icon's; 0: nothing to say
// The speakers in one line: a room; "A, B"; "A + 5". Too long: the first name is cut with an ellipsis, and "+ N" is always whole
void sb_rooms(const char *first, const char *second, int count, int max, int (*text_w)(const char *), char *out, size_t n);
// One of the ways to say it (each after a '\n'), the first that fits; none: the last, cut with an ellipsis
void sb_say(const char *ways, int max, int (*text_w)(const char *), char *out, size_t n);
