// gallery_logic.h: the Gallery app's arithmetic (owner, 22 Dec 5:40 PM), no LVGL or files: host-tested
// (tests/host/test_gallery.py). The grid: 3 square tiles across, no gaps, 155 px edge to edge, newest first.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define GALLERY_TILE   155                      // a tile, and its thumbnail (RGB565, made once when saved)
#define GALLERY_COLS   3
#define GALLERY_ANIM_BADGE 30                   // an animated drawing's tile badge (camplay_anim_badge)
#define GALLERY_TITLE_Y 66                      // the title's box: UI_SHEET_TOP, 12 px under the grab bar, as Settings
#define GALLERY_TITLE_H 32                      // Inter SemiBold 26's box
#define GALLERY_TOP    (GALLERY_TITLE_Y + GALLERY_TITLE_H + 14)   // 112: the first row, 14 px under the title (Cameras' gap)
#define GALLERY_MAX    240                      // drawings listed (the oldest past it stay on the SD card)
#define GALLERY_THUMB_BYTES (GALLERY_TILE * GALLERY_TILE * 2)
// full screen at the glass's size, shown 1:1 (when a piece is free). 464, not 466: the decoder's widest (CAM_ALERT_PX,
// a multiple of 16); at 466 every decode failed ("didn't open (no decode)", 23 Dec 7:34 AM) and the thumbnail stayed up
#define GALLERY_GLASS  464
// the full picture's side for the PSRAM free and its largest block: the glass's size (shown 1:1, plays an animated
// drawing's frames, drags at full speed) by the camera player's own rule (camplay_fits: one block for it, 300 KB
// left after), else Messages' size. Was a block of 464 px + 64 KB: evenings sat at 416-448 KB, inside that gap
int gallery_full_side(size_t free_now, size_t largest);
#define GALLERY_GROW_WAIT_MS 500              // the full picture waits at most this for the grow's own picture to go
#define GALLERY_FULL   352                      // full screen: decoded at Messages' size, shown scaled to the circle
// LVGL's scale for a full-screen picture of this side: exactly 1:1 (a plain copy, no transform) at the glass's size
static inline int gallery_full_scale(int side) { return side == GALLERY_GLASS ? 256 : 256 * 466 / side; }
#define GALLERY_DOTS   9                        // page dots shown at most (a window round the current one)

static inline int gallery_tile_x(int i) { return (i % GALLERY_COLS) * GALLERY_TILE; }
static inline int gallery_tile_y(int i) { return GALLERY_TOP + (i / GALLERY_COLS) * GALLERY_TILE; }
static inline int gallery_rows(int n) { return (n + GALLERY_COLS - 1) / GALLERY_COLS; }
// the tiles to hold pixels for, scrolled to scroll_y in a view view_h tall: the visible rows and one more each
// way. [*first, *last] (tile indexes); false: none (n == 0)
bool gallery_window(int scroll_y, int view_h, int n, int *first, int *last);
// "Today 1:27 PM", "Yesterday 9:05 AM", "Dec 20, 1:27 PM" (at, now: local time)
void gallery_when(time_t at, time_t now, char *out, size_t n);
// a gallery file's number: "00000012.jpg" -> 12; -1 for anything else (wanted the extension ext)
long gallery_id_of(const char *name, const char *ext);
// the page dots: at most GALLERY_DOTS of n, a window holding cur; *first and *count
void gallery_dots(int n, int cur, int *first, int *count);
