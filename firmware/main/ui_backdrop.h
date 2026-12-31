#pragma once
// A gradient backdrop made of opaque dithered bands: two colours across the top, a third
// rising from below (the look of Music's backdrop, owner 11 Dec). Every frame is a plain copy
// of small tiles that stay in the data cache, not a full-screen picture read from PSRAM and
// not a see-through layer: the cheapest full-screen backdrop this panel can have. One object
// copies the tile rows straight onto the strip (36 tiled images cost a draw call per 4 rows).
// (perf/30fps, 13 Dec: the chat's blurred-pal picture cost about 10 ms of every frame.)
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "lvgl.h"

#define UI_BD_ROWS    8      // the top's tile: the width x 8 rows, RGB565
#define UI_BD_ROWS_B  4      // a band's tile: x 4 rows (the dither's period)
#define UI_BD_BAND_H  8      // the bands below the glow's start
#define UI_BD_GLOW_Y  184    // where the bottom colour starts rising (a multiple of 8)
#define UI_BD_H       466
#define UI_BD_NBANDS  (1 + (UI_BD_H - UI_BD_GLOW_Y + UI_BD_BAND_H - 1) / UI_BD_BAND_H)

// Messages' and Alerts' gradient, the same for every pal (owner, 22 Dec 12:25 PM: "just the same purple
// 4-color gradient when the purple monster is shown ... it doesn't change, even if you switch avatars").
// The purple monster's own colours, worked out as the keychain did per pal until then (avatar_pal_colours
// at 65%: every other pixel, near-black left out), averaged over the 60 frames of its idle.bin.
#define PUFFS_PURPLE_TL 0x786474   // top left
#define PUFFS_PURPLE_TR 0x947D86   // top right
#define PUFFS_PURPLE_B  0x473A49   // rising from the bottom

typedef struct {
    int w;
    lv_obj_t *box;                          // draws the bands (hide it to hide the backdrop)
    lv_obj_t *more;                         // a second view of the same bands (Music's Volume panel)
    uint16_t *tile[UI_BD_NBANDS];           // PSRAM, small separate pieces
    lv_image_dsc_t dsc[UI_BD_NBANDS];
    uint32_t col[3];                        // the colours the tiles hold (set again with the same ones: nothing to do)
    bool partly;                            // a fade is between two parts: only some tiles hold them yet
} ui_backdrop_t;

// The backdrop's object, made once as a child of parent (w wide, the screen's height), hidden.
// Called a second time with the same b: one more view of the same bands under another parent
lv_obj_t *ui_backdrop_create(ui_backdrop_t *b, lv_obj_t *parent, int w);
// The three colours (0xRRGGBB). Tiles are allocated when missing, only if PSRAM keeps `floor`
// bytes free after them. false: no room (nothing shown; the caller keeps its plain colour)
// The same three colours as the tiles already hold: nothing is redrawn (Messages opens with them).
bool ui_backdrop_set(ui_backdrop_t *b, uint32_t top_left, uint32_t top_right, uint32_t bottom, size_t floor);
// The same, a third of the screen at a time (part 0, 1, 2, in order, one a frame): a fade between two songs' colours, with
// what moves over it (a long title) never waiting for a whole screen. In place: no second set of tiles. Only on tiles that
// are there; false: they aren't. Neighbouring parts differ by one small step until part 2 is in.
#define UI_BD_PARTS 3
bool ui_backdrop_fade_part(ui_backdrop_t *b, const uint32_t col[3], int part);
// The tiles back to PSRAM (the objects stay, hidden)
void ui_backdrop_free(ui_backdrop_t *b);
bool ui_backdrop_ready(const ui_backdrop_t *b);
size_t ui_backdrop_bytes(int w);

// Text drawn straight over a gradient gets Music's faint soft shadow (owner, 11 Dec 12:28 for
// Music; 13 Dec: "add that glow to all text and titles over a gradient"): the same text in
// black at ~35%, 1 px lower, drawn under the label by the label itself. No second object,
// nothing to keep in step; inside a ui_cache row it is part of the row's one-time picture.
#define UI_BD_SHADOW_OPA 90
#define UI_BD_SHADOW_DY  1
void ui_backdrop_text_shadow(lv_obj_t *label);
