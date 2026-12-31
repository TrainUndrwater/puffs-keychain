// The pictures behind Now's rows (29 Dec), one RGB565 picture a row, made once and then only copied: the weather's
// sky as it is now, and the playing song's cover with its own colour fading darker to the right. Pure C, no LVGL
// (tests/host/test_now.py draws them on the Mac too). The row's round corners are the image's own clip.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "now_logic.h"
#define NOW_PIC_W   430   // the widest row's; a narrower one shows its left part (a cover) or its right (the sky's things)
#define NOW_PIC_H   NOW_CELL_H
#define NOW_COVER_W NOW_CELL_H   // the cover, square, flush with the row's left edge
#define NOW_ROW_COL 0x26262B

typedef enum { SKY_NONE, SKY_SUN, SKY_CLOUD, SKY_RAIN, SKY_SNOW, SKY_NIGHT, SKY_N } now_sky_t;
now_sky_t now_sky(int code, int is_day);          // a weather code (WMO) and day or night; either < 0 or unknown: SKY_NONE
void now_sky_draw(uint16_t *px, now_sky_t k);     // NOW_PIC_W x NOW_PIC_H
// cover: n x n (n >= NOW_COVER_W); its middle fills the left; col: 0xRRGGBB, darkened till white text reads on it
// flat: that colour as it is, all over (play again)
void now_music_draw(uint16_t *px, const uint16_t *cover, int n, uint32_t col, bool flat);
uint32_t now_card_dark(uint32_t col);
