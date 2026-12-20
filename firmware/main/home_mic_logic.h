// home_mic_logic.h: the home mic button's picture and when it shows (no LVGL: host tests run it).
#pragma once
#include <stdint.h>
#include <stdbool.h>

#define HM_R        32         // the button's radius
#define HM_D        (2 * HM_R + 2)   // the picture: the disc and its 1 px edge
#define HM_FILL     0x2965     // #2C2C2E in RGB565
#define HM_FILL_A   242        // 95%
#define HM_EDGE_A   31         // the 1 px white edge at 12%

// The button, drawn once: rgb/a are HM_D x HM_D (RGB565A8). glyph_rgb/glyph_a: the white mic,
// g x g, put in the middle.
void hm_render(uint16_t *rgb, uint8_t *a, const uint16_t *glyph_rgb, const uint8_t *glyph_a, int g);

// Shown on a resting home only: home in front (no panel, sheet or Messages), not listening, not the
// doze / ZZZ rest screen, not covered (the Watching list over home).
bool hm_shown(bool on_home, bool listening, int rest_stage, bool covered);
