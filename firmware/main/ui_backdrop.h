#pragma once
// A gradient backdrop made of opaque dithered bands: two colours across the top, a third
// rising from below (the look of Music's backdrop, 11 Dec). Every frame is a plain copy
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

// Messages' and Alerts' gradient, the same for every pal (22 Dec).
// The purple monster's own colours, worked out as the keychain did per pal until then (at 65%: every other pixel, near-black left out), averaged over the 60 frames of its idle.bin.
#define PUFFS_PURPLE_TL 0x786474   // top left
#define PUFFS_PURPLE_TR 0x947D86   // top right
#define PUFFS_PURPLE_B  0x473A49   // rising from the bottom

typedef struct {   // how a fade went, for the log
    int ms, held;                           // its own clock; and how long a still picture had stood in for it
    int frames, busy, slowest;              // the steps drawn, and from one to the next: in all, the longest (ms)
    int whole;                              // of them with the busy slabs too (ui_backdrop_slabs)
} ui_bd_faded_t;

typedef struct {
    int w;
    lv_obj_t *box;                          // draws the bands (hide it to hide the backdrop)
    lv_obj_t *more;                         // a second view of the same bands (the drawer's, the voice messages')
    uint16_t *tile[UI_BD_NBANDS];           // PSRAM, small separate pieces
    lv_image_dsc_t dsc[UI_BD_NBANDS];
    uint32_t col[3];                        // the colours shown (set again with the same ones: nothing to do)
    // a fade (ui_backdrop_fade)
    bool live;                              // the tiles don't hold them (yet): each row is worked out as it's drawn
    bool drawn, asked;                      // the last step has been on the glass; it was asked for
    int8_t filled;                          // so many tiles hold the fade's end already
    lv_timer_t *fade;                       // runs only during one
    uint32_t from[3], to[3], last, ask_at, seen_at;
    int len;
    ui_bd_faded_t f;
    bool (*covered)(void);
    void (*done)(const ui_bd_faded_t *f);
    const int16_t *cut;                     // ui_backdrop_slabs
    int8_t cuts;
    uint16_t busy;
    uint32_t was[3];                        // the colours the busy slabs were last asked for with
} ui_backdrop_t;

// The backdrop's object, made once as a child of parent (w wide, the screen's height), hidden.
// Called a second time with the same b: one more view of the same bands under another parent
lv_obj_t *ui_backdrop_create(ui_backdrop_t *b, lv_obj_t *parent, int w);
// The three colours (0xRRGGBB). Tiles are allocated when missing, only if PSRAM keeps `floor`
// bytes free after them. false: no room (nothing shown; the caller keeps its plain colour)
// The same three colours as the tiles already hold: nothing is redrawn (Messages opens with them).
bool ui_backdrop_set(ui_backdrop_t *b, uint32_t top_left, uint32_t top_right, uint32_t bottom, size_t floor);
// From the colours shown to these over ms, ease in and out, the whole backdrop together, a step every frame, from wherever
// a fade already under way has got to. No picture is blended: the three colours are, and each row is worked out from them
// straight into the strip in internal RAM (ui_blend.h), with the resting tiles' own arithmetic, so its two ends are the
// resting pictures. The tiles get the end's colours meanwhile, one a step. Nothing is allocated. covered (may be NULL): a
// still picture of the screen stands in for it now, the fade waits. done (may be NULL): it's there. false: no tiles, or
// these colours already (shown, or on their way).
bool ui_backdrop_fade(ui_backdrop_t *b, const uint32_t to[3], int ms, bool (*covered)(void), void (*done)(const ui_bd_faded_t *f));
// What lies on the backdrop is drawn again with it, and costs more than the backdrop does. So a fade's steps can ask for the
// screen in slabs, each as wide as the box: slab k from row cut[k] to the next one (even numbers, the first 0, the last slab
// to the bottom; at most 16; the table is kept, not copied). Bit k of busy: much lies on it, and it's left out of a step while
// its colours are within UI_BD_LAG of 255 of the ones it shows (half a step of 6 bits, a quarter of one of 5: only the dither
// differs). The other slabs take every step; the fade's last one is always the whole box. Without this: all of it, every step
#define UI_BD_LAG 2
void ui_backdrop_slabs(ui_backdrop_t *b, const int16_t *cut, int cuts, uint16_t busy);
const uint32_t *ui_backdrop_to(const ui_backdrop_t *b);   // the colours it shows, or is on its way to
// The tiles back to PSRAM (the objects stay, hidden)
void ui_backdrop_free(ui_backdrop_t *b);
bool ui_backdrop_ready(const ui_backdrop_t *b);
size_t ui_backdrop_bytes(int w);

// Text drawn straight over a gradient gets Music's faint soft shadow (11 Dec for
// Music; 13 Dec: the glow on all text over a gradient): the same text in
// black at ~35%, 1 px lower, drawn under the label by the label itself. No second object,
// nothing to keep in step; inside a ui_cache row it is part of the row's one-time picture.
#define UI_BD_SHADOW_OPA 90
#define UI_BD_SHADOW_DY  1
void ui_backdrop_text_shadow(lv_obj_t *label);
