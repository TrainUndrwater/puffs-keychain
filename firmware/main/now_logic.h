// Now (29 Dec): the page a pull down on home brings in. What it shows, in which order and where: no LVGL, tested on the
// host (tests/host/test_now.py).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NOW_FRESH_S   (30 * 60)   // an alert's line, for the half hour after it came

// Three rows (29 Dec): what's on or just came, the weather, the music. One that has nothing to say goes, and
// the others are centred. Every card is as tall as the weather (30 Dec). Brightness is always
// the last, and out of sight under the glass till the page is scrolled up (30 Dec)
#define NOW_ROWS  3
#define NOW_CELLS 4
#define NOW_CELL_H 104        // the one height, brightness too
#define NOW_GAP   15
#define NOW_CELL_R (NOW_CELL_H / 2)
#define NOW_BATT_Y 20         // the battery, 24 px high: 18 px over the first of three
#define NOW_BATT_H 24
#define NOW_HIDDEN_Y 470      // brightness at rest, whatever the number of cards
#define NOW_GRAB_Y 432        // the bar over them: it stays put
#define NOW_SPLIT 176         // the event's part when a fresh alert shares its row ...
#define NOW_SPLIT_3 138       // ... and in the narrower row of three
typedef enum { NOW_TOP, NOW_WEATHER, NOW_BOTTOM, NOW_BRIGHT } now_row_t;
typedef enum { TOP_NONE, TOP_EVENT, TOP_ALERT, TOP_BOTH } now_top_t;
typedef enum { BOTTOM_NONE, BOTTOM_PLAYING, BOTTOM_AGAIN } now_bottom_t;
typedef struct { now_row_t what; int x, y, w, h, r; bool three; } now_place_t;   // r: its round corners; three: all three rows are there
now_top_t now_top(bool event, bool alert);
now_bottom_t now_bottom(bool playing, bool recent);
int now_rows(now_top_t top, bool weather, now_bottom_t bottom, now_place_t out[NOW_CELLS]);   // how many, from the top, in the page's own px; brightness is the last
int now_scroll_full(int n);                              // how far a page of n (now_rows) scrolls; 0: it all shows
int now_bright_y(int scroll, int own, int full);         // where brightness is on the glass: under it at rest, NOW_GAP under the last card at the end
bool now_fresh(int64_t at, int64_t now);                 // seconds; false for a time that isn't known yet
int now_glass_x(int y0, int y1, int pad);                // the leftmost x that's on the round glass from y0 to y1, pad px inside it

// The long event it shows (over an hour, the Mac says which): the one that's on, else today's next; from 6 PM with nothing
// left today, tomorrow's first. Local time (localtime_r)
#define NOW_LONG_S  (60 * 60)
#define NOW_EVENING 18
typedef struct { char title[48]; int64_t start, end; } now_event_t;
typedef struct { char big[8], title[64], sub[40], less[24]; bool ends; } now_event_words_t;   // less: sub when that is too wide, "Wed to 12:30" (the end time is never cut)
                                                                                      // ends: "<title> ends" (the title gives way, not "ends")
int now_event(const now_event_t *ev, int n, int64_t now);            // its index, or -1
void now_event_words(const now_event_t *ev, int64_t now, now_event_words_t *out);

// The music card's button (30 Dec): one send a tap. IDLE: it can be tapped; STARTING: sent, more taps do nothing; FAILED: a tap tries again
typedef enum { AGAIN_IDLE, AGAIN_STARTING, AGAIN_FAILED, AGAIN_RETRYING } now_again_t;   // RETRYING: only what the card says
#define NOW_AGAIN_MS 150000                               // no answer this long: it didn't start
bool now_again_tap(now_again_t *s, int64_t *since, int64_t now);           // true: send it
bool now_again_step(now_again_t *s, int64_t since, int64_t now, int res);  // res: music_again_result; true: it changed
#define NOW_PRESS_MS 20000                                // ... to a pause, or a play of what's loaded
typedef enum { PRESS_PAUSE, PRESS_PLAY, PRESS_AGAIN } now_press_t;   // what the tap asked for: never "the other one"
now_again_t now_press_true(now_again_t s, now_press_t what, bool playing);     // what plays is what it asked for: it's done
bool now_shows_pause(now_again_t s, now_press_t what, bool playing);           // its icon: from the tap on what was asked for, back if it's refused
bool now_bars_on(now_again_t s, now_press_t what, bool playing);               // the bars over the cover: it plays, and nothing else was asked for
// Its second line, the best first: the first that fits is said, and only the last (a room's name) is ever cut
typedef struct { char t[3][72]; int n; } now_lines_t;
void now_music_says(now_again_t s, now_press_t what, bool last, const char *where, const char *why, now_lines_t *out);   // last: nothing plays, the newest Recent
