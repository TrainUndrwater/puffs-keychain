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
