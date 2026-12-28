// The drawer's icons and the sleep z's, kept deflated in the app image (icons_z.c, tools/deflate_icons.py) and inflated
// by the ROM's tinfl into PSRAM only while they show (27 Dec: 311 KB of pixels sat in PSRAM from boot, CONFIG_SPIRAM_RODATA).
// Display lock held for all of it.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"
#include "icons_z.h"

// The drawer's icons: RGB565A8 100x100 (headers from the first begin), .data NULL while the drawer is away (never drawn then)
extern lv_image_dsc_t icon_chat, icon_pals, icon_settings, icon_music, icon_cameras, icon_guide, icon_gallery, icon_notes;

// The pull begins (or a tap opens it): a buffer for all eight. Where from, in order: a free frame block (bigbuf), PSRAM
// with room to spare, else the pal's frames are asked for (it's covered) and the icons come once they're lent; until
// then each tile is a plain disc of its colour with its name. Returns true when a buffer is held now.
bool drawer_icons_begin(void);
// Inflates what's still to do: every icon whose top is above `page_px` (how much of the drawer's page is on screen,
// from its top, plus a look ahead) now, then more while under budget_us. true when all eight are in.
bool drawer_icons_step(const int16_t *icon_top, int page_px, int budget_us);   // icon_top: by IZ_*, NULL: all now
// The drawer is hidden: the buffer goes back (and the pal's frames, if they were lent); one log line for the open
void drawer_icons_end(void);
bool drawer_icons_held(void);   // between begin and end
int drawer_icon_index(const lv_image_dsc_t *d);   // IZ_* (icons_z.h), -1: not one of them
bool drawer_icon_ready(const lv_image_dsc_t *d);   // its pixels are in
uint32_t drawer_icon_tint(const lv_image_dsc_t *d);   // its plain tile's colour (RGB888)

// The z's pixels (ARGB8888), shared by the small z's (ZU_FX) and the big Z's one-off scale (ZU_BIG): inflated when the
// first user takes them, freed when the last lets go. NULL: no room (the caller shows its fallback).
#define ZU_FX  1u
#define ZU_BIG 2u
const uint8_t *zzz_use(unsigned who, bool on);   // on: the pixels (zzz0, then zzz1, then zzz2, one block); off: NULL
const uint8_t *zzz_px(int i);   // one Z's pixels while someone holds them, else NULL

// Inflates one stream into out (exactly b->len bytes). false on a bad stream (out partly written).
bool iz_inflate(const iz_blob_t *b, uint8_t *out);
