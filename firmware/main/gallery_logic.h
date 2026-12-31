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
// The grid itself starts under the title: the black strip above it is never redrawn or sent again while it scrolls
// (it was a fifth of every frame, tiles drawn and then covered in black)
#define GALLERY_GRID_Y (GALLERY_TITLE_Y + GALLERY_TITLE_H)   // 98
#define GALLERY_GRID_H (466 - GALLERY_GRID_Y)
#define GALLERY_AHEAD      2                    // rows made ready past the view each way, read while nothing moves
#define GALLERY_AHEAD_BUSY 1                    // ... with a drawing open or on its way, or a call on: their room comes first
#define GALLERY_HOLD_ROWS  8                    // never more rows than this held (24 thumbnails, 1.1 MB of PSRAM)
#define GALLERY_AHEAD_FREE (900 * 1024)         // PSRAM free for a row past the next one to be read (else not ahead)
#define GALLERY_MAX    240                      // drawings listed (the oldest past it stay on the SD card)
// A call over an open drawing (29 Dec): its picture in one of the face's two lent frame blocks costs the call nothing (on
// home the face holds both); elsewhere in PSRAM it moves into a free one; none free: it stays only with this much PSRAM
// free (a call from home took ~1020 KB at its low, 29 Dec 15:33, and a margin), else its thumbnail stands in till the end
#define GALLERY_CALL_FREE  (1200 * 1024)
typedef enum { GC_KEEP, GC_MOVE, GC_SMALL } gallery_call_t;
gallery_call_t gallery_call_pic(bool in_frame_block, int frame_blocks_free, size_t free_now);
// ---- your drawing as your own message (29 Dec, the approved mockup): a 184 px blue square, the picture in it 8 px in. Its
// pixels are the thumbnail made GALLERY_MINE_PX wide once, its corners already in the bubble's blue: a plain picture, no
// mask and no alpha as Messages scrolls
#define GALLERY_MINE     184
#define GALLERY_MINE_IN  8   // (the mockup said 7 with a rounder bubble: at Messages' own corner the square picture would poke out)
#define GALLERY_MINE_PX  (GALLERY_MINE - 2 * GALLERY_MINE_IN)
#define GALLERY_TALK_ON_S 180
void gallery_mine_make(uint16_t *out, int d, int r, uint16_t edge, const uint16_t *thm, int s);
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
// the rows on the glass, scrolled to scroll_y in a view view_h tall (the screen's own top to its bottom); false: none
bool gallery_rows_seen(int scroll_y, int view_h, int n, int *r0, int *r1);
// the tiles to hold pixels for: the rows on the glass and `ahead` more each way; with ahead over 1, what one end of
// the list doesn't use goes to the other side, up to GALLERY_HOLD_ROWS in all (at the top: more rows below).
// [*first, *last] (tile indexes); false: none (n == 0)
bool gallery_window(int scroll_y, int view_h, int n, int ahead, int *first, int *last);
// how many rows tile i is from the ones on the glass (0: on it), for the order they are read in
static inline int gallery_rows_away(int i, int r0, int r1)
{
    int r = i / GALLERY_COLS;
    return r < r0 ? r0 - r : r > r1 ? r - r1 : 0;
}
// "Today 1:27 PM", "Yesterday 9:05 AM", "Dec 20, 1:27 PM" (at, now: local time)
void gallery_when(time_t at, time_t now, char *out, size_t n);
// a gallery file's number: "00000012.jpg" -> 12; -1 for anything else (wanted the extension ext)
#define GALLERY_SAMPLE_MOVING 99999998       // the talk practice's made-up drawings (gallery_talk.c): never a real one,
#define GALLERY_SAMPLE_STILL  99999999       // never listed, and gone after it
static inline bool gallery_sample_id(uint32_t id) { return id >= GALLERY_SAMPLE_MOVING; }
static inline const char *gallery_folder(uint32_t id) { return gallery_sample_id(id) ? "practice" : "gallery"; }   // theirs is never among the real ones
long gallery_id_of(const char *name, const char *ext);
// the page dots: at most GALLERY_DOTS of n, a window holding cur; *first and *count
void gallery_dots(int n, int cur, int *first, int *count);

// ---- Push to delete (29 Dec). A drawing as a card: half of GALLERY_GLASS, so a full picture is halved once
#define GALLERY_CARD    232
#define GALLERY_CARD_R  36
#define GALLERY_CARD_X  ((466 - GALLERY_CARD) / 2)
#define GALLERY_CARD_Y  82
_Static_assert(GALLERY_CARD * 2 == GALLERY_GLASS, "halved, not scaled");
#define GALLERY_DIP     143     // a tile under a finger: 0.92 (tile_cb)
#define GALLERY_ROUND   466     // the open one: as wide as the glass
#define GALLERY_GIVE_R  16
#define GALLERY_GIVE_DIM 64     // the grid round it, of 255
// A square picture at any size, its corners cut: what moves is drawn by this. dst: the pixel (bx, by) of the glass; clip and x, y: glass px
void gallery_zoom(uint16_t *dst, int stride, int bx, int by, int cx1, int cy1, int cx2, int cy2, const uint16_t *src, int side, int x, int y, int size, int r);
int gallery_zoom_in(int r, int y);   // how much of row y of a corner is cut
void gallery_card_make(uint16_t *out, const uint16_t *src, int side);   // out: GALLERY_CARD square; side: src's (a thumbnail, or a full picture)
#define GALLERY_UNDO_MS    6000
#define GALLERY_DEL_WAIT   250                  // Delete answers this long after the menu has landed, no sooner
// Where a drawing goes among ids, newest (highest) first
int gallery_place(const uint32_t *ids, int n, uint32_t id);
// What a deleted drawing leaves beside its missing JPEG: "00000012.thm", "00000012.json", "a00000012". Its number, else -1
long gallery_left_of(const char *name);
// The highest number ever used, as it's kept on the card. 0: none, or not one
uint32_t gallery_top_read(const char *text);
