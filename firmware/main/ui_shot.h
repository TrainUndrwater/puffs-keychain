// ui_shot.h: a still picture of an object, in bands (22 Dec, "messages sheet" 14.9 fps). lv_snapshot_take wants
// one piece of memory for the whole picture: 424 KB for a full-screen RGB565 sheet, and in a call PSRAM's largest
// piece was often 264-416 KB, so Messages came up drawing its live rows instead. Bands need only pieces of
// whole / n, and are drawn by LVGL as lv_snapshot draws, so the pixels are the same. LVGL task / display lock held.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "lvgl.h"

#define UI_SHOT_BANDS 8

typedef struct {
    lv_draw_buf_t *band[UI_SHOT_BANDS];
    int n;              // bands held (0: no picture)
    int band_h;         // rows in each (the last may have fewer)
    lv_area_t area;     // what the picture shows, on the screen: the object and what it draws past its edges
} ui_shot_t;

// RGB565, in `bands` bands (1..UI_SHOT_BANDS). false: no room for one of them (nothing is kept)
bool ui_shot_take(ui_shot_t *s, lv_obj_t *obj, int bands);
// only this part of it (on the screen), e.g. a see-through cell together with the page behind it
bool ui_shot_take_part(ui_shot_t *s, lv_obj_t *obj, const lv_area_t *part, int bands);
void ui_shot_free(ui_shot_t *s);
// row y of the picture (0 = area.y1), from its first pixel (area.x1); NULL past its ends
const uint8_t *ui_shot_row(const ui_shot_t *s, int32_t y);
// bytes one picture of w x h RGB565 takes in n bands (the largest piece: whole bytes / n, rounded up to a row)
size_t ui_shot_band_bytes(int32_t w, int32_t h, int n);
// How many bands to take, given PSRAM's largest free piece and all that is free: the fewest (1 and up) whose piece,
// with UI_SHOT_PIECE_SLACK, fits the largest piece, while `floor` bytes stay free after all of them; 0: no picture
#define UI_SHOT_PIECE_SLACK 1024   // a draw buffer's own header and alignment, and the heap's per piece
int ui_shot_bands_for(int32_t w, int32_t h, size_t largest, size_t free_total, size_t floor);
