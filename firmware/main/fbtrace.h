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

// Always on, cheap (bottom line hunt, owner 13 Dec 11:21 AM): for every flush that reaches the
// bottom rows, the mean brightness (0-255) of rows FB_PROBE_Y0..465 over the middle 200 columns,
// as LVGL sent them. fbtrace_probe_log() prints them with the flushed areas that touched them:
// a dark row in the log is LVGL's drawing; a line on the glass the log doesn't show is the panel.
#define FB_PROBE_Y0 440
#define FB_PROBE_N  (466 - FB_PROBE_Y0)
void fbtrace_probe_rows(uint8_t *luma, const uint8_t *src, int src_stride, int x1, int y1, int x2, int y2);   // pure
void fbtrace_probe_start(void);
void fbtrace_probe_log(void);

// The colour LVGL last sent for rows FB_RGB_Y0..465 (middle 200 columns, mean RGB565), kept from
// every flush. fbtrace_rgb_log(why) prints the rows that aren't black: a pink row in it while the
// glass is black below the drawer's icons means LVGL sent it; black there while the glass shows
// pink means the panel kept old pixels (drawer pill, owner photo 13 Dec 2:22 PM: rows ~428-440).
#define FB_RGB_Y0 420
#define FB_RGB_N  (466 - FB_RGB_Y0)
void fbtrace_probe_rgb(uint16_t *rgb, const uint8_t *src, int src_stride, int x1, int y1, int x2, int y2);   // pure
void fbtrace_rgb_log(const char *why);   // display lock held
