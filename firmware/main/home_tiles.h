// home_tiles.h: UI v2's mic and Sonos buttons as the Apps drawer's own round tiles (HOME_BTN_D square,
// RGB565A8, made by tools/make_home_tiles.py; owner, 19 Dec 1:11 PM). Drawn 1:1, never scaled.
#pragma once
#include "lvgl.h"

extern const lv_image_dsc_t home_tile_sonos;      // the Music (Sonos) tile, a white note
extern const lv_image_dsc_t home_tile_sonos_on;   // the same while Sonos plays: the conic gradient (owner, 22 Dec 3:42 PM)
