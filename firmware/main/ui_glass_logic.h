// ui_glass_logic.h: the glass look for home's buttons and the face's top pill (owner, 19 Dec 12:43 PM:
// "the depth, or like the inner bevel ... with the Apple examples"). One picture per button or pill,
// drawn once (no per-frame shadows): a rounded shape (a circle when r is half its height) with a fill
// fading top to bottom, a 1 px white rim, a bright inner highlight along the top edge, a soft inner
// shadow along the bottom and a small drop shadow under it. No LVGL: host tests run it.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define GL_PAD 6   // room round the shape for the drop shadow (the picture is w + 2 pad by h + 2 pad)

typedef struct {
    uint32_t fill;       // 0xRRGGBB
    uint8_t a_top, a_bot;   // the fill's opacity at the top and the bottom (radial from the top middle when radial)
    bool radial;
    uint8_t rim_a;       // the 1 px white rim
    uint8_t hi_a;        // the inner top highlight (white) at its brightest
    uint8_t shade_a;     // the inner bottom shadow (black)
    uint8_t drop_a;      // the outer drop shadow (black), 2 px lower
} gl_look_t;

// The buttons: a faint white radial fill (22% at the top to 6%), rim 18%
#define GL_LOOK_BUTTON { 0xFFFFFF, 56, 15, true, 46, 150, 80, 70 }
// The pill: a dark 75% fill, the same rim, highlight and shadow
#define GL_LOOK_PILL   { 0x1C1C1E, 191, 191, false, 46, 150, 80, 70 }

// rgb/a: (w + 2 GL_PAD) x (h + 2 GL_PAD), RGB565A8 planes, the shape at (GL_PAD, GL_PAD)
void gl_render(uint16_t *rgb, uint8_t *a, int w, int h, int r, const gl_look_t *look);
// Put an A8 mask (g_w x g_h, its colour col) over the picture at (x, y): a white glyph, a text run
void gl_put_mask(uint16_t *rgb, uint8_t *a, int pw, int ph, const uint8_t *m, int g_w, int g_h, int x, int y, uint32_t col);
// The same for a picture with its own colours (ARGB8888, straight alpha, as LVGL's snapshot gives)
void gl_put_argb(uint16_t *rgb, uint8_t *a, int pw, int ph, const uint8_t *argb, int stride, int g_w, int g_h, int x, int y);
