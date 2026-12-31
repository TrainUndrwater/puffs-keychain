// The three small bars over the playing song's cover on Now (30 Dec): they say it's music, and that it plays.
#pragma once
#include <stdbool.h>
#include "lvgl.h"
#define NOW_BARS_W 25
#define NOW_BARS_H 30
#define NOW_BARS_MS 66                   // ~15 steps a second, and only this small box is drawn for one
// may: may they move now? No: they stand as they are, and nothing is drawn
lv_obj_t *now_bars(lv_obj_t *par, int x, int y, bool (*may)(void));
