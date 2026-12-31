// ui_grow_logic: a cell drawn larger from its picture, its corners rounded at the larger size; and how much it may grow
// on the round glass. No LVGL here: tests/host/test_ui_grow.py
#pragma once
#include <stdint.h>

#define UI_GROW_ONE 4096   // full size
// How large a cell at x, y (w x h, corners r) may get: 16 px wider, 5 % at most, and never past the glass (it grows less)
int ui_grow_most(int x, int y, int w, int h, int r);
// The cell at x, y, k/UI_GROW_ONE as large round its middle, into the rows of dst (RGB565) between cx1..cx2, cy1..cy2; what is
// outside its corners stays as it was. bx, by: where dst begins. src: the cell at full size, square, sst pixels a row
void ui_grow_blit(uint16_t *dst, int stride, int bx, int by, int cx1, int cy1, int cx2, int cy2,
                  const uint16_t *src, int sst, int x, int y, int w, int h, int r, int k);
