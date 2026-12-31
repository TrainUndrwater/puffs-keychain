// The waiting drawing's look (29 Dec: tiles that fill in, with a busy pencil): the numbers behind it, no
// hardware, compiled and run on the host (tests/host/test_drawing_wait.py). draw_wait.c draws it.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define DW_NX 8                  // the bubble's tiles, across and down
#define DW_NY 6
#define DW_N (DW_NX * DW_NY)
#define DW_BADGE 68              // the pencil's purple disc, px
#define DW_BG 0x33264A           // the bubble while it waits
#define DW_C_BADGE 0xAF52DE
#define DW_TILE_MS 700           // one tile easing in, with a light flash
#define DW_SCRIB_MS 2200         // the pencil: across in three waves (78%), then back
#define DW_TRAIL 40              // the line it leaves, in this many pieces at most

int dw_order(int cell);                          // which turn this tile takes (0 the first): spread about, each once
int dw_tiles(int permille);                      // how many tiles that much of the wait shows
uint32_t dw_tile_rgb(int cell, int age_ms);      // its colour, age_ms after its turn came (RGB)
// The pencil t_ms in: its offset from the badge's middle, in 1/16 px; how much of its line shows (0..DW_TRAIL pieces); the line's opacity
void dw_pencil(uint32_t t_ms, int *dx16, int *dy16, int *trail, int *trail_opa);
void dw_trail_pt(int k, float *x, float *y);     // the line's k-th point (0..DW_TRAIL), from the badge's middle

typedef enum { DW_SENDING, DW_DRAWING, DW_BRINGING } dw_step_t;
const char *dw_step_text(dw_step_t s);
