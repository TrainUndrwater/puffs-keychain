// What LVGL actually sent to the panel (red line / sliver hunt, sheet #36/#43, 13 Dec): while on,
// every flushed area is copied into a 466x466 RGB565 copy in PSRAM (434 KB, only while on).
// GET /api/screen?fb=1 returns that copy instead of a fresh render: a mark in it came from
// LVGL's drawing; a mark on the glass but not in it never came from LVGL (the panel kept it).
// POST /api/show "fbtrace on" / "fbtrace off"; turning it on asks for one full redraw.
#pragma once
#include <stdbool.h>
#include <stdint.h>
bool fbtrace_set(bool on);           // false: no room for the copy
const uint16_t *fbtrace_buf(void);   // NULL while off
void fbtrace_copy(uint16_t *dst, const uint8_t *src, int src_stride, int x1, int y1, int x2, int y2);   // pure
