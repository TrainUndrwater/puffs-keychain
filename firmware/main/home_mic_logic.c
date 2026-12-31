// home_mic_logic.c: see home_mic_logic.h.
#include "home_mic_logic.h"
#include <math.h>
#include <string.h>

static uint16_t mix565(uint16_t a, uint16_t b, int t)   // t 0..255: a toward b
{
    int r = ((a >> 11) * (255 - t) + (b >> 11) * t) / 255;
    int g = (((a >> 5) & 63) * (255 - t) + ((b >> 5) & 63) * t) / 255;
    int bl = ((a & 31) * (255 - t) + (b & 31) * t) / 255;
    return (uint16_t)((r << 11) | (g << 5) | bl);
}

void hm_render(uint16_t *rgb, uint8_t *a, const uint16_t *glyph_rgb, const uint8_t *glyph_a, int g)
{
    const float c = HM_D / 2.0f, r = HM_R + 1;   // the edge is the outermost pixel
    for (int y = 0; y < HM_D; y++)
        for (int x = 0; x < HM_D; x++) {
            int i = y * HM_D + x;
            float dx = x + 0.5f - c, dy = y + 0.5f - c, d = sqrtf(dx * dx + dy * dy);
            float cov = r - d + 0.5f;   // anti-aliased rim
            cov = cov < 0 ? 0 : cov > 1 ? 1 : cov;
            float edge = d > r - 1.5f ? 1 : 0;   // the 1 px ring just inside the rim
            rgb[i] = edge ? mix565(HM_FILL, 0xFFFF, HM_EDGE_A) : HM_FILL;
            a[i] = (uint8_t)(cov * HM_FILL_A + 0.5f);
        }
    int o = (HM_D - g) / 2;
    for (int y = 0; y < g; y++)
        for (int x = 0; x < g; x++) {
            int t = glyph_a[y * g + x];
            if (!t) continue;
            int i = (y + o) * HM_D + x + o;
            rgb[i] = mix565(rgb[i], glyph_rgb[y * g + x], t);
            a[i] = (uint8_t)(a[i] + (255 - a[i]) * t / 255);
        }
}

bool hm_shown(bool on_home, bool listening, int rest_stage, bool covered)
{
    return on_home && !listening && rest_stage == 0 && !covered;
}

hm_place_t hm_place(bool on_home, bool drawing, bool listening, int rest_stage, bool alerts, bool clip)
{
    if (hm_shown(on_home, listening, rest_stage, alerts || clip)) return HM_HOME;
    return hm_shown(drawing, listening, rest_stage, alerts) ? HM_DRAWING : HM_NONE;
}

bool hm_bar_up(bool bar_moving, bool strip_on, bool call_home, bool demo)
{
    return bar_moving || (strip_on && (call_home || demo));
}

bool hm_music_tap_acts(bool bar_up)
{
    return !bar_up;
}
