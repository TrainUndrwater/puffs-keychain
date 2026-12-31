// lcd_strip_logic.h: LVGL's draw strips, in one place. The strip height is CONFIG_PUFFS_LCD_BUF_LINES
// (config/shipped.cfg); every buffer and count that follows from it is worked out here. Pure arithmetic,
// no LVGL, no IDF: the host test compiles this file.
//
// 28 Dec: 48 -> 40 lines, ~15 KB of internal RAM back (2 x 466 x 8 x 2 bytes). A full frame goes in 12
// strips instead of 10: a little more flush overhead per frame (byte swap, DMA setup, the flush callback),
// and each strip's burst on the bus is shorter (~0.9 ms instead of ~1.1), so the TE margin (32 rows)
// keeps more room over a burst than before.
#pragma once
#include <stddef.h>

#define LCD_W 466   // the glass LVGL draws, in pixels a row
#define LCD_H 466

// bytes of one RGB565 draw strip of `lines` rows
static inline size_t lcd_strip_bytes(int lines) { return (size_t)LCD_W * (size_t)lines * 2; }

// internal RAM the draw strips take: `bufs` strips (2: LVGL's two, or LVGL's one and the turn buffer)
static inline size_t lcd_strips_internal(int bufs, int lines) { return (size_t)bufs * lcd_strip_bytes(lines); }

// strips LVGL sends for a redraw of `rows` rows (the last one shorter)
static inline int lcd_strips_for(int rows, int lines) { return lines > 0 && rows > 0 ? (rows + lines - 1) / lines : 0; }
