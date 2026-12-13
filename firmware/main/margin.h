// The controller rows LVGL never writes (bottom line, owner 13 Dec 11:21 AM). Turned 90 degrees
// the controller has 480 row addresses; LVGL's 466 rows go to addresses gap..gap+465. The rest
// are filled with a copy of the LVGL row next to them, so if the glass shows any of them they
// carry on the picture instead of drawing a line.
#pragma once
#include <stdint.h>
#define MARGIN_ADDRS 480
#define MARGIN_H     466
// which LVGL row fills controller address addr: 0 above, MARGIN_H - 1 below, -1 for LVGL's own
int margin_src(int addr, int gap);
// one panel row from an LVGL row: byte-swapped the way the flush sends RGB565 to the panel
void margin_row(uint16_t *dst, const uint16_t *lvgl_row, int n);

// the probe colour for controller address y (an even row): 0..3 for the top margin
// pairs (0-1 red, 2-3 green, 4-5 blue, 6-7 yellow), 4..6 for 474-479 (magenta, cyan,
// orange), -1 for a content row
int margin_probe_slot(int y);

// When the margins are rewritten (13 Dec 2:22 PM: Music's pink bottom row stayed on the black
// drawer). A changed edge row is never dropped: within MARGIN_GAP_US of the last write it waits,
// and the tick (an LVGL timer, every 50 ms) writes it once the gap has passed.
#define MARGIN_GAP_US 100000
typedef struct { int pending; int64_t last_us; } margin_sched_t;
// an edge row changed in a flush at now: 1 = write the margins now
int margin_on_change(margin_sched_t *s, int64_t now_us);
// the timer: 1 = a deferred change is due, write the margins now
int margin_on_tick(margin_sched_t *s, int64_t now_us);
// the margins were just written (any path)
void margin_written(margin_sched_t *s, int64_t now_us);
