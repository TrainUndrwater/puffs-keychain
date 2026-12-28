// The Watch home screen (home_watch.h). Spec: watch-home-kit/WATCH-HOME-SPEC.md (18 Dec 2026).
//
// How it stays cheap (the ladder: remove, do once, do less, cache, only then speed up):
//  - remove: the pal doesn't play behind the face (avatar_face: hidden, frames held)
//  - do once: the backdrop (the pal over its own gradient, blurred ~26 px, ~45% bright) is made once per pal
//    in a background task and kept as one RGB565 picture in PSRAM; the clock's digits are baked
//    into the firmware (oswald_110_clock.c holds only "0123456789:")
//  - do less: a 1 s timer sets the clock's text only when the minute changes, so the minute
//    repaints the clock's box alone (and the date's at midnight); nothing else redraws
//  - cache: each card is drawn once into an ARGB8888 picture (lv_snapshot); a drag only moves
//    those pictures and resizes the plain rounded boxes peeking behind (no text on them)
#include "esp_attr.h"   // EXT_RAM_BSS_ATTR
#include "montserrat_cut.h"
#include "home_watch.h"
#include "voicechat.h"
#include "use_log.h"   // the same numbers to battery.log (no serial)
#include "ui_meas.h"   // the tear meter's stack line (27 Dec)
#include "home_watch_logic.h"
#include "avatar.h"
#include "nav.h"
#include "watch.h"
#include "music.h"
#include "sprites.h"
#include "wallclock.h"
#include "ui_drag.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "nvs.h"
#include "cJSON.h"
#include "bsp/esp-bsp.h"
#include "lvgl.h"
#include "misc/cache/instance/lv_image_cache.h"   // lv_image_cache_drop

static const char *TAG = "homewatch";

LV_FONT_DECLARE(oswald_110_clock);       // Oswald Regular 110 px (SIL OFL 1.1), digits and colon only
LV_FONT_DECLARE(inter_medium_40_date);   // Inter Medium, digits and capitals only
LV_FONT_DECLARE(inter_semibold_27);      // the cards' two lines

#define SCR 466
// the face (the playground's numbers)
#define DATE_X     62
#define DATE_Y     99      // the first baseline at ~128 (CSS top 92, line-height 1.08)
#define DATE_PITCH 43      // 40 px x 1.08
#define DATE_COL   0x8DB4E4
// The clock's box stays 16 px inside the round glass at its top-right corner, and clear of the date
// (owner, 18 Dec 9:01 PM photo: the last digit was cut by the edge at 120 px, right edge 420, top 107)
#define CLOCK_RX   51      // right edge at 466 - 51 = 415
#define CLOCK_Y    115     // the box 115..207 (110 px Oswald, line height 92)
#define CLOCK_COL  0xB4CFEE
// the Smart Stack
// Inside the glass (owner, 18 Dec 9:03 PM photo: "App cards are clipping"): the card's corners clear
// the round edge over its whole height (y 256..374, where the chord allows x ~48..418), centred
#define ST_X 50
#define ST_Y 256
#define ST_W 366           // x 50..416
#define ST_H 170           // the card and the two peeking behind it
#define CARD_H 118
#define CARD_R 34
#define TILE_D 66
#define CARD_PAD 24
#define TEXT_X (CARD_PAD + TILE_D + 18)
#define TEXT_W (ST_W - TEXT_X - CARD_PAD)
#define CARD_LINE_H 33     // inter_semibold_27's line height: one line, no more
#define CARD_T1_Y   24
#define CARD_T2_Y   61     // ends at 94, inside the 118 px card
#define T1_COL 0xFFFFFF
#define T2_COL 0xE4E8EE
#define FLIP_MS 320
// the card colours (spec)
#define COL_CAL   0xFF6B5E
#define COL_MAIL  0x4DA3FF
#define COL_TODO  0x30C75E
#define COL_CAM   0xFF5FC8
#define COL_WATCH 0xC08CFF
#define COL_ASK   0xFFB340
#define COL_WX    0x3A8CFF
#define COL_MUSIC 0xFF375F
#define WX_KEEP_S (3 * 3600)   // a weather answer counts as "cached" for three hours

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

// ------------------------------------------------------------------ state
static bool s_on;                 // the choice is Watch
static bool s_shown;              // the face is up
static lv_obj_t *s_face, *s_bg, *s_date, *s_clock, *s_stack, *s_park;
static lv_obj_t *s_rect[3], *s_pic[2];   // the peeking boxes (back to front), then the pictures (under, over)
static lv_timer_t *s_clock_timer;
static int s_shown_min = -1, s_shown_mday = -1;

typedef struct {
    uint8_t kind;
    char id[24];
    char t1[64], t2[96];
    char type[10], source[12];
    bool cam;
    uint32_t col;
} hw_card_t;
EXT_RAM_BSS_ATTR static hw_card_t s_deck[HW_MAX_CARDS];   // PSRAM (19 Dec: internal RAM)
static int s_n, s_idx;
static uint32_t s_deck_sig;
static lv_draw_buf_t *s_cpic[HW_MAX_CARDS];   // a card's picture, made when needed (idx and its neighbours)

// a flip in progress
static int s_dir;                 // +1 the next card comes forward, -1 the previous one, 0 at rest
static float s_t;                 // 0..1 through the flip
static bool s_commit;             // the running animation ends on the new card
static bool s_pressed, s_dragging;
static ui_drag_t s_g;
static int s_py0, s_px0;
static bool s_moved;   // the finger wandered (sideways too): not a tap

// measurement: frames while the stack moves, redraws while the face sits
static int64_t s_meas_t0, s_meas_render, s_render_t;
static int s_meas_frames, s_meas_max;
static bool s_meas;
static int s_idle_renders;
// What asked for the idle redraws: the areas invalidated while the face sat, counted (the idle line
// names the most asked, so an object can be found by its box)
#define INV_SLOTS 6
static struct { lv_area_t a; int n; } s_inv[INV_SLOTS];
static int64_t s_idle_from;

// ------------------------------------------------------------------ the backdrop
// The pal's still over the gradient, blurred and dimmed once, kept in PSRAM. Made by a one-shot task
// (sprites_load_still reads the card); watched for a pal change once a second.
#define BD_Q 4
#define BD_N ((SCR + BD_Q - 1) / BD_Q)   // 117: the blur runs at quarter size
#define BD_R 6                            // three box passes of radius 6 at 1/4 size ~ a 26 px Gaussian
static uint16_t *s_bd_px;                 // the picture on the face (LVGL's)
static lv_image_dsc_t s_bd_dsc;
static char s_bd_pal[40];                 // whose picture it is
static volatile uint16_t *s_bd_new;       // made by the task, taken by the tick
static char s_bd_new_pal[40];
static volatile bool s_bd_busy;
static char s_bd_want[40];
static bool s_released;   // the camera player covers everything: no backdrop, no card pictures (home_watch_release)
EXT_RAM_BSS_ATTR static char s_bd_rel_pal[40];            // whose backdrop the camera player let go (made again with the same colours)
static volatile int64_t s_bd_fail_at;

// The pal's own gradient (owner, 18 Dec 9:01 PM: "Make darker. 4 gradient of the avatar"): three
// colours taken from the pal (avatar_pal_colours; Messages and Alerts use a fixed purple since 22 Dec), laid out as
// ui_backdrop lays them: the top-left colour across to the top-right one, the bottom colour rising
// from UI_BD_GLOW_Y. Taken in the tick (the display lock), handed to the task.
#define BD_GLOW_Y 184                     // ui_backdrop's UI_BD_GLOW_Y
#define BD_KEEP   115                     // brightness kept, of 256 (~45%): white text reads on it
static uint32_t s_bd_col[3] = { 0x2A2F3A, 0x2A2F3A, 0x2A2F3A };   // tl, tr, bottom (until the pal gives its own)
static void grad_at(int x, int y, int *r, int *g, int *b)
{
    const uint32_t tl = s_bd_col[0], tr = s_bd_col[1], bo = s_bd_col[2];
    int c[3];
    for (int k = 0; k < 3; k++) {
        int sh = 16 - 8 * k;
        int top = (int)((tl >> sh) & 255) + ((int)((tr >> sh) & 255) - (int)((tl >> sh) & 255)) * x / (SCR - 1);
        int bot = (int)((bo >> sh) & 255);
        c[k] = y <= BD_GLOW_Y ? top : top + (bot - top) * (y - BD_GLOW_Y) / (SCR - 1 - BD_GLOW_Y);
    }
    *r = c[0]; *g = c[1]; *b = c[2];
}

static void box_line(const uint16_t *in, uint16_t *out, int n, int step)   // one row or column, 3 channels
{
    for (int c = 0; c < 3; c++) {
        int sum = 0;
        for (int d = -BD_R; d <= BD_R; d++) sum += in[(d < 0 ? 0 : d >= n ? n - 1 : d) * step + c];
        for (int i = 0; i < n; i++) {
            out[i * step + c] = (uint16_t)(sum / (2 * BD_R + 1));
            int add = i + 1 + BD_R, drop = i - BD_R;
            sum += in[(add >= n ? n - 1 : add) * step + c] - in[(drop < 0 ? 0 : drop) * step + c];
        }
    }
}

static uint16_t *backdrop_make(const char *pal)
{
    int64_t t0 = esp_timer_get_time();
    int w = 0, h = 0;
    uint16_t *still = pal && *pal ? (uint16_t *)sprites_load_still(pal, &w, &h) : NULL;
    uint16_t *a = heap_caps_malloc((size_t)BD_N * BD_N * 3 * 2 * 2, MALLOC_CAP_SPIRAM);
    if (!a) { if (still) heap_caps_free(still); return NULL; }
    uint16_t *b = a + BD_N * BD_N * 3;
    const int ox = (SCR - w) / 2, oy = (SCR - h) / 2;   // where home shows it (the sprite is centred)
    // 1. quarter size: each 4x4 block of (the pal over the gradient), in 1/16ths of a level.
    //    The pal's black is its background: near-black lets the gradient through.
    for (int cy = 0; cy < BD_N; cy++)
        for (int cx = 0; cx < BD_N; cx++) {
            int sr = 0, sg = 0, sb = 0;
            for (int j = 0; j < BD_Q; j++) {
                int y = cy * BD_Q + j;
                if (y >= SCR) y = SCR - 1;
                for (int i = 0; i < BD_Q; i++) {
                    int x = cx * BD_Q + i, r, g, bl;
                    grad_at(x < SCR ? x : SCR - 1, y, &r, &g, &bl);
                    int fx = x - ox, fy = y - oy;
                    if (still && fx >= 0 && fx < w && fy >= 0 && fy < h) {
                        uint16_t p = still[fy * w + fx];
                        int pr = (p >> 11) << 3, pg = ((p >> 5) & 0x3F) << 2, pb = (p & 0x1F) << 3;
                        int al = (pr + pg + pb) * 255 / 96;   // black: 0, anything lit: the pal
                        if (al > 255) al = 255;
                        r += (pr - r) * al / 255; g += (pg - g) * al / 255; bl += (pb - bl) * al / 255;
                    }
                    sr += r; sg += g; sb += bl;
                }
            }
            uint16_t *o = a + (cy * BD_N + cx) * 3;
            o[0] = (uint16_t)sr; o[1] = (uint16_t)sg; o[2] = (uint16_t)sb;   // x16 / 16 samples = 1/16 units
        }
    if (still) heap_caps_free(still);
    // 2. three box passes each way (~ a Gaussian)
    for (int pass = 0; pass < 3; pass++) {
        for (int y = 0; y < BD_N; y++) box_line(a + y * BD_N * 3, b + y * BD_N * 3, BD_N, 3);
        for (int x = 0; x < BD_N; x++) box_line(b + x * 3, a + x * 3, BD_N, BD_N * 3);
    }
    // 3. full size, bilinear, ~45% bright, dithered to RGB565 (4x4 ordered: no bands in the gradient)
    uint16_t *dst = heap_caps_malloc((size_t)SCR * SCR * 2, MALLOC_CAP_SPIRAM);
    if (!dst) { heap_caps_free(a); return NULL; }
    static const uint8_t bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    uint16_t *line = heap_caps_malloc(SCR * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    for (int y = 0; y < SCR; y++) {
        int fy = (y * 256 + 128) / BD_Q - 128;
        if (fy < 0) fy = 0;
        int y0 = fy >> 8, wy = fy & 255, y1 = y0 + 1 < BD_N ? y0 + 1 : y0;
        uint16_t *out = line ? line : dst + y * SCR;
        for (int x = 0; x < SCR; x++) {
            int fx = (x * 256 + 128) / BD_Q - 128;
            if (fx < 0) fx = 0;
            int x0 = fx >> 8, wx = fx & 255, x1 = x0 + 1 < BD_N ? x0 + 1 : x0;
            const uint16_t *p00 = a + (y0 * BD_N + x0) * 3, *p01 = a + (y0 * BD_N + x1) * 3;
            const uint16_t *p10 = a + (y1 * BD_N + x0) * 3, *p11 = a + (y1 * BD_N + x1) * 3;
            int v[3];
            for (int c = 0; c < 3; c++) {
                int top = p00[c] * (256 - wx) + p01[c] * wx, bot = p10[c] * (256 - wx) + p11[c] * wx;
                int m = (int)(((int64_t)top * (256 - wy) + (int64_t)bot * wy) >> 16);   // 1/16 units, 0..4080
                v[c] = m * BD_KEEP >> 8;                                                  // ~45%: dark
            }
            int d = bayer[y & 3][x & 3];
            int r5 = (v[0] * 31 / 255 + d) >> 4, g6 = (v[1] * 63 / 255 + d) >> 4, b5 = (v[2] * 31 / 255 + d) >> 4;
            if (r5 > 31) r5 = 31;
            if (g6 > 63) g6 = 63;
            if (b5 > 31) b5 = 31;
            out[x] = (uint16_t)((r5 << 11) | (g6 << 5) | b5);
        }
        if (line) memcpy(dst + y * SCR, line, SCR * 2);
    }
    free(line);
    heap_caps_free(a);
    ESP_LOGI(TAG, "backdrop for %s (%dx%d still) made in %d ms", pal && *pal ? pal : "(no pal)", w, h,
             (int)((esp_timer_get_time() - t0) / 1000));
    return dst;
}

static void backdrop_task(void *arg)
{
    (void)arg;
    char pal[40];
    strlcpy(pal, s_bd_want, sizeof(pal));
    uint16_t *px = backdrop_make(pal);
    if (px) {
        strlcpy(s_bd_new_pal, pal, sizeof(s_bd_new_pal));
        __sync_synchronize();   // the name before the picture: the tick takes both once it sees the picture
        s_bd_new = px;
    } else s_bd_fail_at = now_ms();   // no PSRAM for it now: try again in 30 s, not every second
    s_bd_busy = false;
    vTaskDeleteWithCaps(NULL);
}

static void backdrop_request(const char *pal)
{
    if (s_bd_busy || s_released) return;
    strlcpy(s_bd_want, pal ? pal : "", sizeof(s_bd_want));
    s_bd_busy = true;
    if (xTaskCreatePinnedToCoreWithCaps(backdrop_task, "wfaceblur", 4096, NULL, 2, NULL, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
        s_bd_busy = false;
        ESP_LOGW(TAG, "backdrop: no task");
    }
}

static void backdrop_take(void)   // display lock held
{
    uint16_t *px = (uint16_t *)s_bd_new;
    if (!px) return;
    s_bd_new = NULL;
    uint16_t *old = s_bd_px;
    s_bd_px = px;
    strlcpy(s_bd_pal, s_bd_new_pal, sizeof(s_bd_pal));
    memset(&s_bd_dsc, 0, sizeof(s_bd_dsc));
    s_bd_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_bd_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    s_bd_dsc.header.w = SCR;
    s_bd_dsc.header.h = SCR;
    s_bd_dsc.header.stride = SCR * 2;
    s_bd_dsc.data_size = SCR * SCR * 2;
    s_bd_dsc.data = (const uint8_t *)px;
    if (old) lv_image_cache_drop(&s_bd_dsc);
    lv_image_set_src(s_bg, &s_bd_dsc);
    lv_obj_remove_flag(s_bg, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(s_bg);
    if (old) heap_caps_free(old);
    ESP_LOGI(TAG, "backdrop up; PSRAM free %u KB (largest %u KB), internal free %u KB",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    use_log("backdrop up; PSRAM free %u KB (largest %u KB), internal free %u KB",
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024),
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
}

static void backdrop_free(void)   // display lock held
{
    if (!s_bd_px) return;
    lv_obj_add_flag(s_bg, LV_OBJ_FLAG_HIDDEN);
    lv_image_set_src(s_bg, NULL);
    lv_image_cache_drop(&s_bd_dsc);
    heap_caps_free(s_bd_px);
    s_bd_px = NULL;
    s_bd_pal[0] = 0;
}

// ------------------------------------------------------------------ clock and date
static void clock_refresh(bool force)   // display lock held
{
    if (!wallclock_valid()) {   // no time yet: nothing rather than a wrong clock
        if (force) { lv_label_set_text(s_clock, ""); lv_label_set_text(s_date, ""); }
        s_shown_min = s_shown_mday = -1;
        return;
    }
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    int m = tm.tm_hour * 60 + tm.tm_min;
    char buf[16];
    if (force || m != s_shown_min) {   // the clock's box only (the label invalidates its own area)
        hw_clock_text(tm.tm_hour, tm.tm_min, buf, sizeof(buf));
        lv_label_set_text(s_clock, buf);
        s_shown_min = m;
    }
    if (force || tm.tm_mday != s_shown_mday) {   // and the date's at midnight
        hw_date_text(tm.tm_wday, tm.tm_mon, tm.tm_mday, buf, sizeof(buf));
        lv_label_set_text(s_date, buf);
        s_shown_mday = tm.tm_mday;
    }
}
static void clock_timer_cb(lv_timer_t *t) { (void)t; clock_refresh(false); }

// ------------------------------------------------------------------ the cards
static lv_obj_t *mk(lv_obj_t *parent, int w, int h, int r, uint32_t col, lv_opa_t opa)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, r, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(col), 0);
    lv_obj_set_style_bg_opa(o, opa, 0);
    return o;
}

static void cloud_icon(lv_obj_t *tile)   // weather: a white cloud, three puffs on a flat base
{
    lv_obj_t *c = mk(tile, 38, 26, 0, 0, LV_OPA_TRANSP);
    lv_obj_center(c);
    lv_obj_t *p;
    p = mk(c, 16, 16, LV_RADIUS_CIRCLE, 0xFFFFFF, LV_OPA_COVER); lv_obj_set_pos(p, 3, 8);
    p = mk(c, 20, 20, LV_RADIUS_CIRCLE, 0xFFFFFF, LV_OPA_COVER); lv_obj_set_pos(p, 11, 0);
    p = mk(c, 14, 14, LV_RADIUS_CIRCLE, 0xFFFFFF, LV_OPA_COVER); lv_obj_set_pos(p, 22, 8);
    p = mk(c, 32, 12, 6, 0xFFFFFF, LV_OPA_COVER); lv_obj_set_pos(p, 3, 13);
}

// One card, built in the hidden park, drawn once into an ARGB8888 picture, then deleted.
static lv_draw_buf_t *card_picture(const hw_card_t *c)
{
    int64_t t0 = esp_timer_get_time();
    lv_obj_t *o = mk(s_park, ST_W, CARD_H, CARD_R, 0x262C36, LV_OPA_COVER);   // opaque: nothing behind shows through (9:01 PM)
    lv_obj_set_style_border_width(o, 1, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_opa(o, 26, 0);                            // rgba(255,255,255,.10)
    lv_obj_t *tile = mk(o, TILE_D, TILE_D, LV_RADIUS_CIRCLE, c->col, LV_OPA_COVER);
    lv_obj_align(tile, LV_ALIGN_LEFT_MID, CARD_PAD, 0);
    if (c->kind == HW_CARD_ALERT) {
        lv_obj_t *ic = watch_alert_tile_icon(tile, c->type, c->source, c->cam);   // the alerts' own glyphs, white
        lv_obj_set_style_transform_scale(ic, 384, 0);   // 22 -> 33 px (drawn once, into the picture)
        lv_obj_set_style_transform_pivot_x(ic, 11, 0);
        lv_obj_set_style_transform_pivot_y(ic, 11, 0);
        lv_obj_center(ic);
    } else if (c->kind == HW_CARD_WEATHER) {
        cloud_icon(tile);
    } else {
        lv_obj_t *n = lv_label_create(tile);
        lv_obj_set_style_text_font(n, &montserrat_36_cut, 0);
        lv_obj_set_style_text_color(n, lv_color_hex(0xFFFFFF), 0);
        lv_label_set_text(n, c->kind == HW_CARD_MUSIC ? LV_SYMBOL_AUDIO : LV_SYMBOL_BELL);
        lv_obj_center(n);
    }
    for (int i = 0; i < 2; i++) {
        lv_obj_t *l = lv_label_create(o);
        lv_obj_set_style_text_font(l, &inter_semibold_27, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(i ? T2_COL : T1_COL), 0);
        // one line each, "..." at the end: a fixed one-line height, so a long title can't wrap onto the
        // line under it (owner, 18 Dec 9:01 PM: "There's some overlapping text")
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(l, TEXT_W, CARD_LINE_H);
        lv_label_set_text(l, i ? c->t2 : c->t1);
        lv_obj_set_pos(l, TEXT_X, *c->t2 ? (i ? CARD_T2_Y : CARD_T1_Y) : (CARD_H - CARD_LINE_H) / 2);   // one line: centred
        if (i && !*c->t2) lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
    }
    lv_draw_buf_t *b = lv_snapshot_take(o, LV_COLOR_FORMAT_ARGB8888);
    lv_obj_delete(o);
    ESP_LOGI(TAG, "card picture \"%.20s\" in %d ms%s", c->t1, (int)((esp_timer_get_time() - t0) / 1000), b ? "" : " (no room: FAILED)");
    return b;
}

static void pic_free(int i)
{
    if (i < 0 || i >= HW_MAX_CARDS || !s_cpic[i]) return;
    for (int k = 0; k < 2; k++)
        if (lv_image_get_src(s_pic[k]) == (const void *)s_cpic[i]) {
            lv_image_set_src(s_pic[k], NULL);
            lv_obj_add_flag(s_pic[k], LV_OBJ_FLAG_HIDDEN);
        }
    lv_image_cache_drop(s_cpic[i]);
    lv_draw_buf_destroy(s_cpic[i]);
    s_cpic[i] = NULL;
}
static void pics_free_all(void) { for (int i = 0; i < HW_MAX_CARDS; i++) pic_free(i); }
static lv_draw_buf_t *pic(int i)   // card i's picture, made now if missing
{
    if (i < 0 || i >= s_n) return NULL;
    if (!s_cpic[i]) s_cpic[i] = card_picture(&s_deck[i]);
    return s_cpic[i];
}
static void pics_keep_near(void)   // only the front card and its neighbours keep a picture (PSRAM)
{
    for (int i = 0; i < HW_MAX_CARDS; i++)
        if (s_cpic[i] && (i < s_idx - 1 || i > s_idx + 1 || i >= s_n)) pic_free(i);
}

// ------------------------------------------------------------------ the stack's layout
// Slots: -1 gone above (y -90, invisible), 0 the front, 1 and 2 peeking (+24 px at 0.86, +44 at 0.76:
// narrower than the glass's chord at their bottom edges), 3 hidden behind. Scaled from the card's
// bottom edge, as the playground does. Apple's way (9:03 PM, "How does Apple handle this"): only the
// front card draws words; the ones behind are plain dimmed slivers.
typedef struct { float y, sc, op; uint32_t col; float a; } slot_t;
static const slot_t SLOT[5] = {
    // opaque fills (9:01 PM): the playground's see-through colours, mixed over a dark backdrop once
    { -90, 1.00f, 0.00f, 0x262C36, 1.00f },
    { 0, 1.00f, 1.00f, 0x262C36, 1.00f },
    { 24, 0.86f, 1.00f, 0x333A46, 1.00f },
    { 44, 0.76f, 1.00f, 0x2C3E5C, 1.00f },
    { 44, 0.74f, 0.00f, 0x2C3E5C, 1.00f },
};
static float lerp(float a, float b, float t) { return a + (b - a) * t; }
static uint32_t mix(uint32_t a, uint32_t b, float t)
{
    int r = (int)lerp((a >> 16) & 255, (b >> 16) & 255, t), g = (int)lerp((a >> 8) & 255, (b >> 8) & 255, t),
        bl = (int)lerp(a & 255, b & 255, t);
    return (uint32_t)((r << 16) | (g << 8) | bl);
}
static slot_t slot_at(float s)   // s in -1..3
{
    if (s < -1) s = -1;
    if (s > 3) s = 3;
    int k = (int)(s + 1);   // 0..4
    if (k >= 4) return SLOT[4];
    float f = s + 1 - k;
    const slot_t *p = &SLOT[k], *q = &SLOT[k + 1];
    return (slot_t){ lerp(p->y, q->y, f), lerp(p->sc, q->sc, f), lerp(p->op, q->op, f), mix(p->col, q->col, f), lerp(p->a, q->a, f) };
}
static void rect_put(lv_obj_t *r, float s, float keep)   // a peeking box at slot s; keep: how much of it shows (0..1)
{
    slot_t g = slot_at(s);
    int w = (int)(ST_W * g.sc + 0.5f), h = (int)(CARD_H * g.sc + 0.5f);
    int opa = (int)(255 * g.op * g.a * keep + 0.5f);
    if (opa <= 2) { lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN); return; }
    lv_obj_remove_flag(r, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_size(r, w, h);
    lv_obj_set_pos(r, (ST_W - w) / 2, (int)(g.y + CARD_H - h));
    lv_obj_set_style_radius(r, (int)(CARD_R * g.sc), 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(g.col), 0);
    lv_obj_set_style_bg_opa(r, (lv_opa_t)opa, 0);
    lv_obj_set_style_border_opa(r, (lv_opa_t)(26 * g.op * keep), 0);
}
static void pic_put(lv_obj_t *im, int card, float s, float opa01)   // a card's picture at slot s (not scaled)
{
    lv_draw_buf_t *b = card >= 0 && card < s_n ? s_cpic[card] : NULL;
    int opa = (int)(255 * opa01 + 0.5f);
    if (!b || opa <= 2) { lv_obj_add_flag(im, LV_OBJ_FLAG_HIDDEN); return; }
    if (lv_image_get_src(im) != (const void *)b) lv_image_set_src(im, b);
    lv_obj_remove_flag(im, LV_OBJ_FLAG_HIDDEN);
    slot_t g = slot_at(s);
    lv_obj_set_style_translate_y(im, (int)(g.y + CARD_H * (1 - g.sc)), 0);
    lv_obj_set_style_image_opa(im, (lv_opa_t)opa, 0);
}

// Everything in the stack for flip direction dir at t (dir 0: at rest)
static void layout(int dir, float t)
{
    s_dir = dir;
    s_t = t;
    if (!s_n) {
        for (int k = 0; k < 3; k++) lv_obj_add_flag(s_rect[k], LV_OBJ_FLAG_HIDDEN);
        for (int k = 0; k < 2; k++) lv_obj_add_flag(s_pic[k], LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (dir >= 0) {
        // forward (or rest), Apple's way: the front card slides up and off as one picture, words and
        // all; the next one grows from its sliver into the front as a plain shape, and its words come
        // when it has settled (flip_done lays it out at rest). Never two cards' words at once.
        pic_put(s_pic[1], s_idx, -t * (dir ? 1 : 0), 1 - (dir ? t : 0));   // over: the front card
        lv_obj_add_flag(s_pic[0], LV_OBJ_FLAG_HIDDEN);                       // no words on the one arriving
        for (int j = 3, k = 0; j >= 1; j--) {
            if (!dir && j == 3) continue;
            int c = s_idx + j;
            lv_obj_t *r = s_rect[k++];
            if (c >= s_n) { lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN); continue; }
            rect_put(r, j - (dir ? t : 0), 1);
        }
        if (!dir) lv_obj_add_flag(s_rect[2], LV_OBJ_FLAG_HIDDEN);
    } else {
        // back: the previous card slides down into the front as one picture; the front one drops its
        // words at once and shrinks back to the first sliver as a plain shape (the first card: a little give)
        float out = s_idx > 0 ? 0 : 1;
        pic_put(s_pic[1], s_idx - 1, -1 + t, t);     // over: the one coming back
        pic_put(s_pic[0], s_idx, t, out);            // under: the front, fading as it goes back
        for (int j = 2, k = 0; j >= 0; j--) {
            int c = s_idx + j;
            lv_obj_t *r = s_rect[k++];
            if (c >= s_n) { lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN); continue; }
            rect_put(r, j + t, j == 0 ? 1 - out : 1);
        }
    }
}

// ------------------------------------------------------------------ flipping
static void inv_cb(lv_event_t *e)
{
    if (!s_shown || s_meas) return;
    const lv_area_t *a = lv_event_get_param(e);
    int k, low = 0;
    for (k = 0; k < INV_SLOTS; k++) {
        if (s_inv[k].n && !memcmp(&s_inv[k].a, a, sizeof(*a))) { s_inv[k].n++; return; }
        if (s_inv[k].n < s_inv[low].n) low = k;
    }
    s_inv[low].a = *a;   // a new area (or the least asked one goes)
    s_inv[low].n = 1;
}
static void idle_report(void)
{
    int k1 = 0, k2 = 0;
    for (int k = 0; k < INV_SLOTS; k++) if (s_inv[k].n > s_inv[k1].n) k1 = k;
    k2 = k1 == 0 ? 1 : 0;
    for (int k = 0; k < INV_SLOTS; k++) if (k != k1 && s_inv[k].n > s_inv[k2].n) k2 = k;
    char top[96] = "";
    if (s_inv[k1].n)
        snprintf(top, sizeof(top), "; most asked %d,%d-%d,%d x%d, %d,%d-%d,%d x%d", (int)s_inv[k1].a.x1, (int)s_inv[k1].a.y1,
                 (int)s_inv[k1].a.x2, (int)s_inv[k1].a.y2, s_inv[k1].n, (int)s_inv[k2].a.x1, (int)s_inv[k2].a.y1,
                 (int)s_inv[k2].a.x2, (int)s_inv[k2].a.y2, s_inv[k2].n);
    unsigned in = (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             in_low = (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024);
    ESP_LOGI(TAG, "face idle: %d redraws in the last minute%s; internal free %u KB (lowest %u KB)", s_idle_renders, top, in, in_low);
    use_log("face idle: %d redraws in the last minute%s; internal free %u KB (lowest %u KB)", s_idle_renders, top, in, in_low);
}
static void meas_render_cb(lv_event_t *e)
{
    int64_t now = esp_timer_get_time();
    if (lv_event_get_code(e) == LV_EVENT_RENDER_START) { s_render_t = now; return; }
    if (!s_render_t) return;
    int ms = (int)((now - s_render_t) / 1000);
    if (s_meas) {
        s_meas_frames++;
        s_meas_render += now - s_render_t;
        if (ms > s_meas_max) s_meas_max = ms;
    } else if (s_shown) s_idle_renders++;
    s_render_t = 0;
}
static void meas_begin(void)
{
    if (s_meas) return;
    s_meas = true;
    s_meas_t0 = esp_timer_get_time();
    s_meas_frames = s_meas_max = 0;
    s_meas_render = 0;
    ui_meas_begin("watch stack");   // the drag or flip, to meas_end (tear meter, 27 Dec)
}
static void meas_end(const char *what)
{
    if (!s_meas) return;
    s_meas = false;
    ui_meas_end_as("watch stack", what, NULL);
    int ms = (int)((esp_timer_get_time() - s_meas_t0) / 1000);
    if (ms < 60) return;
    ESP_LOGI(TAG, "stack %s: %d frames in %d ms (%.1f fps), render avg %d ms, max %d ms", what, s_meas_frames, ms,
             s_meas_frames * 1000.0f / ms, s_meas_frames ? (int)(s_meas_render / 1000 / s_meas_frames) : 0, s_meas_max);
    use_log("homewatch stack %s: %.1f fps (%d frames, max %d ms)", what, s_meas_frames * 1000.0f / ms, s_meas_frames, s_meas_max);
}

// Pictures are made here, in LVGL's own timer (lv_snapshot draws with LVGL's draw units): the front
// card first, then its neighbours, one per call while nothing moves
static void premake_cb(lv_timer_t *tm)
{
    if (s_pressed || s_dir || s_released) return;
    // one try per picture: one that can't be made (no PSRAM) waits for the next change, not every
    // 60 ms (each try relaid the stack: a redraw the face sat through)
    if (s_shown && s_idx < s_n && !s_cpic[s_idx]) { if (pic(s_idx)) layout(0, 0); else lv_timer_pause(tm); return; }
    for (int d = 1; s_shown && d >= -1; d -= 2) {
        int i = s_idx + d;
        if (i >= 0 && i < s_n && !s_cpic[i]) { if (!pic(i)) lv_timer_pause(tm); return; }
    }
    lv_timer_pause(tm);
}
static lv_timer_t *s_premake;
static void premake_soon(void) { if (s_premake) { lv_timer_reset(s_premake); lv_timer_resume(s_premake); } }

static void flip_exec(void *o, int32_t v) { (void)o; layout(s_dir, v / 1000.0f); }
static void flip_done(lv_anim_t *a)
{
    (void)a;
    if (s_commit) {
        s_idx += s_dir;
        ESP_LOGI(TAG, "card %d of %d: %s", s_idx + 1, s_n, s_deck[s_idx].t1);
    }
    s_commit = false;
    layout(0, 0);
    if (!s_pressed) meas_end("flip");
    pics_keep_near();
    premake_soon();
}
static void flip_to(bool commit)   // from s_t to 1 (commit) or back to 0
{
    s_commit = commit;
    float from = s_t, to = commit ? 1 : 0;
    int ms = (int)(FLIP_MS * (from > to ? from - to : to - from));
    if (ms < 40 || !s_dir) { s_t = to; flip_done(NULL); return; }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_stack);
    lv_anim_set_exec_cb(&a, flip_exec);
    lv_anim_set_values(&a, (int32_t)(from * 1000), (int32_t)(to * 1000));
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, flip_done);
    lv_anim_start(&a);
}
static void flip_finish_now(void)   // a new touch: the running flip lands at once
{
    if (lv_anim_delete(s_stack, flip_exec)) { s_t = s_commit ? 1 : 0; flip_done(NULL); }
}

static void open_card(int i)
{
    if (i < 0 || i >= s_n) return;
    const hw_card_t *c = &s_deck[i];
    ESP_LOGI(TAG, "tap: %s card \"%s\"", c->kind == HW_CARD_ALERT ? "alert" : c->kind == HW_CARD_WEATHER ? "weather" : "music", c->t1);
    if (c->kind == HW_CARD_ALERT) watch_open_alert_id(c->id);   // into Messages, as the alert list does
    else if (c->kind == HW_CARD_WEATHER) nav_chat_show();       // Messages, where the weather card is
    else if (c->kind == HW_CARD_MUSIC) nav_open_music();
}

static void stack_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *in = lv_indev_active();
    lv_point_t p = { 0, 0 };
    if (in) lv_indev_get_point(in, &p);
    if (code == LV_EVENT_PRESSED) {
        flip_finish_now();
        s_pressed = true;
        s_dragging = false;
        s_py0 = p.y;
        s_px0 = p.x;
        s_moved = false;
        ui_drag_begin(&s_g, p.y);
        pic(s_idx - 1);   // usually made already (premake); else now, before anything moves
        pic(s_idx + 1);
    } else if (code == LV_EVENT_PRESSING && s_pressed) {
        int dy = ui_drag_move(&s_g, p.y);
        if (LV_ABS(p.x - s_px0) > 12 || LV_ABS(dy) > 12) s_moved = true;
        if (!s_dragging && LV_ABS(dy) > 8) { s_dragging = true; meas_begin(); }
        if (s_dragging && s_n) {
            int dir = dy < 0 ? 1 : -1;
            layout(dir, hw_drag_t(dy, s_idx, s_n));   // the cards follow the finger
        }
    } else if ((code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) && s_pressed) {
        s_pressed = false;
        int dy = p.y - s_py0;
        if (!s_dragging) {
            if (code == LV_EVENT_RELEASED && !s_moved) open_card(s_idx);
            return;
        }
        int go = hw_flip(dy, ui_drag_velocity(&s_g), s_idx, s_n);
        flip_to(go != 0 && go == s_dir);
    }
}

// ------------------------------------------------------------------ the deck
static struct { int temp, hi, lo; bool has_hl; char cond[32], city[40]; int64_t at; } s_wx;
static portMUX_TYPE s_wx_mux = portMUX_INITIALIZER_UNLOCKED;

void home_watch_weather(const char *json)
{
    cJSON *j = json ? cJSON_Parse(json) : NULL;
    if (!j) return;
    const cJSON *t = cJSON_GetObjectItem(j, "temp"), *c = cJSON_GetObjectItem(j, "cond"), *ci = cJSON_GetObjectItem(j, "city");
    const cJSON *hi = cJSON_GetObjectItem(j, "hi"), *lo = cJSON_GetObjectItem(j, "lo");
    if (cJSON_IsNumber(t)) {
        portENTER_CRITICAL(&s_wx_mux);
        s_wx.temp = t->valueint;
        s_wx.has_hl = cJSON_IsNumber(hi) && cJSON_IsNumber(lo);
        s_wx.hi = s_wx.has_hl ? hi->valueint : 0;
        s_wx.lo = s_wx.has_hl ? lo->valueint : 0;
        snprintf(s_wx.cond, sizeof(s_wx.cond), "%s", cJSON_IsString(c) ? c->valuestring : "");
        snprintf(s_wx.city, sizeof(s_wx.city), "%s", cJSON_IsString(ci) ? ci->valuestring : "");
        s_wx.at = time(NULL);
        portEXIT_CRITICAL(&s_wx_mux);
    }
    cJSON_Delete(j);
}

static uint32_t sig_add(uint32_t h, const char *s) { while (*s) h = (h ^ (uint8_t)*s++) * 16777619u; return (h ^ 0xFF) * 16777619u; }

static uint32_t alert_col(const watch_alert_t *a)
{
    if (a->cam) return COL_CAM;
    const char *k = watch_alert_kind(a->type, a->source);
    if (!strcmp(k, "invite")) return COL_CAL;
    if (!strcmp(k, "reply")) return COL_MAIL;
    if (!strcmp(k, "todo")) return COL_TODO;
    if (!strcmp(k, "watch")) return COL_WATCH;
    return COL_ASK;
}

// Gather what the stack shows now; true when it differs from what's up
static bool deck_gather(hw_card_t *deck, int *n_out, uint32_t *sig_out)
{
    EXT_RAM_BSS_ATTR static watch_alert_t al[12];   // PSRAM (19 Dec: internal RAM)
    int na = watch_alerts_copy(al, 12);
    int64_t at[12];
    int age[12];
    for (int i = 0; i < na; i++) { at[i] = al[i].at; age[i] = al[i].age; }
    char wx1[64] = "", wx2[96] = "";
    portENTER_CRITICAL(&s_wx_mux);
    bool wx = s_wx.at && time(NULL) - s_wx.at < WX_KEEP_S;
    if (wx) {
        snprintf(wx1, sizeof(wx1), "%d\xc2\xb0 %s", s_wx.temp, s_wx.cond);
        if (s_wx.has_hl) snprintf(wx2, sizeof(wx2), "H:%d\xc2\xb0  L:%d\xc2\xb0", s_wx.hi, s_wx.lo);
        else snprintf(wx2, sizeof(wx2), "%s", s_wx.city);
    }
    portEXIT_CRITICAL(&s_wx_mux);
    char mt[80] = "", mr[40] = "";
    bool music = music_now_playing(mt, sizeof(mt), mr, sizeof(mr));
    hw_ref_t ref[HW_MAX_CARDS];
    int n = hw_stack_order(at, age, na, false, wx, music, ref, HW_MAX_CARDS);   // no Up next: the bridge sends no calendar yet
    uint32_t h = 2166136261u;
    for (int i = 0; i < n; i++) {
        hw_card_t *c = &deck[i];
        memset(c, 0, sizeof(*c));
        c->kind = ref[i].kind;
        if (c->kind == HW_CARD_ALERT) {
            const watch_alert_t *a = &al[ref[i].alert];
            strlcpy(c->id, a->id, sizeof(c->id));
            strlcpy(c->t1, a->t1, sizeof(c->t1));
            strlcpy(c->t2, a->t2, sizeof(c->t2));
            strlcpy(c->type, a->type, sizeof(c->type));
            strlcpy(c->source, a->source, sizeof(c->source));
            c->cam = a->cam;
            c->col = alert_col(a);
        } else if (c->kind == HW_CARD_WEATHER) {
            strlcpy(c->id, "weather", sizeof(c->id));
            strlcpy(c->t1, wx1, sizeof(c->t1));
            strlcpy(c->t2, wx2, sizeof(c->t2));
            c->col = COL_WX;
        } else {
            strlcpy(c->id, "music", sizeof(c->id));
            strlcpy(c->t1, "Now playing", sizeof(c->t1));
            if (*mt && *mr) snprintf(c->t2, sizeof(c->t2), "%.60s \xc2\xb7 %.30s", mt, mr);
            else strlcpy(c->t2, *mt ? mt : mr, sizeof(c->t2));
            c->col = COL_MUSIC;
        }
        h = sig_add(sig_add(sig_add(h, c->id), c->t1), c->t2);
    }
    *n_out = n;
    *sig_out = h ^ (uint32_t)n;
    return *sig_out != s_deck_sig;
}

static void deck_apply(const hw_card_t *deck, int n, uint32_t sig)   // display lock held, nothing moving
{
    // keep the same card in front, unless a new alert arrived: then the newest is on top
    char front[24] = "";
    if (s_idx < s_n) strlcpy(front, s_deck[s_idx].id, sizeof(front));
    bool new_alert = false;
    for (int i = 0; i < n; i++) {
        if (deck[i].kind != HW_CARD_ALERT) continue;
        bool seen = false;
        for (int k = 0; k < s_n && !seen; k++) seen = !strcmp(s_deck[k].id, deck[i].id);
        if (!seen) new_alert = true;
    }
    pics_free_all();
    memcpy(s_deck, deck, sizeof(hw_card_t) * n);
    int was = s_n;
    s_n = n;
    s_idx = 0;
    if (!(new_alert && was))
        for (int i = 0; i < n; i++)
            if (!strcmp(deck[i].id, front)) { s_idx = i; break; }
    s_deck_sig = sig;
    ESP_LOGI(TAG, "stack: %d cards%s", n, new_alert && was ? " (a new alert: on top)" : "");
    layout(0, 0);
    premake_soon();   // the front card's picture, then its neighbours (LVGL's timer)
}

// ------------------------------------------------------------------ show / hide
static void face_show(bool on)   // display lock held
{
    if (on == s_shown) return;
    s_shown = on;
    if (on) {
        layout(0, 0);
        premake_soon();
        clock_refresh(true);
        lv_timer_resume(s_clock_timer);
        lv_obj_remove_flag(s_face, LV_OBJ_FLAG_HIDDEN);
        s_idle_renders = 0;
        memset(s_inv, 0, sizeof(s_inv));
        s_idle_from = now_ms();
    } else {
        flip_finish_now();
        s_pressed = false;
        meas_end("drag");
        layout(0, 0);   // a drag cut short (talk pressed mid-drag): the stack at rest again
        lv_obj_add_flag(s_face, LV_OBJ_FLAG_HIDDEN);
        lv_timer_pause(s_clock_timer);
    }
    avatar_face(on);   // the pal hidden and its frames held while the face is up
    ESP_LOGI(TAG, "face %s", on ? "up" : "down (the pal is back)");
}

bool home_watch_shown(void) { return s_shown; }
bool home_watch_on(void) { return s_on; }

// The full-screen camera player covers everything (cam_alert.c player mode, memory audit 19 Dec #5):
// the face's blurred backdrop (424 KB) and the stack's card pictures (up to ~506 KB) go back to PSRAM;
// off, the backdrop is made again in its task (~90 ms, same colours) and the pictures by the premake
// timer, front card first. Display lock held.
void home_watch_release(bool on)
{
    if (on == s_released) return;
    if (on) {
        if (s_bd_px) strlcpy(s_bd_rel_pal, s_bd_pal, sizeof(s_bd_rel_pal));
        pics_free_all();
        backdrop_free();
        s_released = true;
        return;
    }
    s_released = false;
    if (s_on && s_face) { layout(0, 0); premake_soon(); }
}

void home_watch_set(bool watch)
{
    if (watch == s_on) return;
    s_on = watch;
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) {
        nvs_set_u8(n, "home_layout", watch ? 1 : 0);
        nvs_commit(n);
        nvs_close(n);
    }
    ESP_LOGI(TAG, "home screen: %s", watch ? "Watch" : "Pals");
    if (!watch) {   // Pals: the face goes and gives its PSRAM back
        face_show(false);
        pics_free_all();
        backdrop_free();
        s_deck_sig = 0;
        s_n = 0;
    }
    // Watch: the next tick makes the backdrop and shows the face
}

static void face_build(void);   // (below: Watch home only)
void home_watch_tick(bool pal_busy)
{
    if (!s_face && !s_on) return;   // Pals home, Watch never picked: nothing made, nothing to do
    static int64_t next_s;
    int64_t now = now_ms();
    bsp_display_lock(-1);
    face_build();   // Watch just picked: made now (once)
    if (!s_face) { bsp_display_unlock(); return; }
    if (s_on) {
        backdrop_take();
        if (now >= next_s) {   // once a second: the pal, the cards
            next_s = now + 1000;
            const char *pal = sprites_active() ? sprites_pal() : "";
            static int col_waits;
            if (!s_released && !s_bd_busy && !s_bd_px && *s_bd_rel_pal && !strcmp(pal ? pal : "", s_bd_rel_pal)) {
                // back from the camera player: the same pal, its colours kept, so made again at once
                // (its frame may not be readable yet: the pal is held under the face)
                s_bd_rel_pal[0] = 0;
                backdrop_request(pal);
            } else if (!s_released && !s_bd_busy && (!s_bd_px || strcmp(pal ? pal : "", s_bd_pal)) && (!s_bd_fail_at || now - s_bd_fail_at > 30000)) {
                // a new pal (or the first time): its own colours, then made again, once. No frame of it
                // to read yet (just booted): wait up to 10 s, then go with dark grey
                uint32_t tl, tr, bo;
                if (avatar_pal_colours(&tl, &tr, &bo, 100)) { s_bd_col[0] = tl; s_bd_col[1] = tr; s_bd_col[2] = bo; col_waits = 0; backdrop_request(pal); }
                else if (++col_waits > 10) { col_waits = 0; backdrop_request(pal); }
            }
            EXT_RAM_BSS_ATTR static hw_card_t deck[HW_MAX_CARDS];   // PSRAM
            int n;
            uint32_t sig;
            if (!s_pressed && !s_dir && deck_gather(deck, &n, &sig)) deck_apply(deck, n, sig);
            if (s_shown && now - s_idle_from >= 60000) {   // redraws while the face sat (no touch) in the last minute
                if (lv_display_get_inactive_time(NULL) >= 60000) idle_report();
                s_idle_renders = 0;
                memset(s_inv, 0, sizeof(s_inv));
                s_idle_from = now;
            }
        }
    }
    face_show(s_on && !pal_busy && !voicechat_on());   // Voice chat (beta): its own home face wins   // (the rest cover, the z's and the green dot sit over it, as over the pal)
    bsp_display_unlock();
}

// 28 Dec: the face's objects (backdrop, clock, date, stack, 3 boxes, 2 pictures; 2 timers; 3 display hooks) are made
// only once Watch is the home choice: at boot if it's saved so, else at the first tick after it's picked
static lv_obj_t *s_home_scr;   // home (the active screen at boot), where the face goes
static void face_build(void)   // display lock held
{
    if (s_face || !s_home_scr) return;
    int64_t t0 = esp_timer_get_time();
    lv_obj_t *home = s_home_scr;
    s_face = mk(home, SCR, SCR, 0, 0x000000, LV_OPA_COVER);   // black until the backdrop is made
    lv_obj_add_flag(s_face, LV_OBJ_FLAG_HIDDEN);
    avatar_put_above_pal(s_face);   // over the pal, under the z's, the status capsule and the talk bubbles
    s_bg = lv_image_create(s_face);
    lv_obj_remove_flag(s_bg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(s_bg, 0, 0);
    lv_obj_add_flag(s_bg, LV_OBJ_FLAG_HIDDEN);
    s_date = lv_label_create(s_face);
    lv_obj_set_style_text_font(s_date, &inter_medium_40_date, 0);
    lv_obj_set_style_text_color(s_date, lv_color_hex(DATE_COL), 0);
    lv_obj_set_style_text_line_space(s_date, DATE_PITCH - inter_medium_40_date.line_height, 0);
    lv_obj_set_pos(s_date, DATE_X, DATE_Y);
    lv_label_set_text(s_date, "");
    s_clock = lv_label_create(s_face);
    lv_obj_set_style_text_font(s_clock, &oswald_110_clock, 0);
    lv_obj_set_style_text_color(s_clock, lv_color_hex(CLOCK_COL), 0);
    lv_obj_set_style_text_letter_space(s_clock, -1, 0);
    lv_obj_align(s_clock, LV_ALIGN_TOP_RIGHT, -CLOCK_RX, CLOCK_Y);
    lv_label_set_text(s_clock, "");
    s_park = mk(s_face, 1, 1, 0, 0, LV_OPA_TRANSP);   // hidden: cards are built here to be pictured
    lv_obj_add_flag(s_park, LV_OBJ_FLAG_HIDDEN);
    s_stack = mk(s_face, ST_W, ST_H, 0, 0, LV_OPA_TRANSP);
    lv_obj_set_pos(s_stack, ST_X, ST_Y);
    lv_obj_add_flag(s_stack, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_remove_flag(s_stack, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);   // drags here are the stack's
    lv_obj_add_event_cb(s_stack, stack_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_stack, stack_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_stack, stack_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_stack, stack_cb, LV_EVENT_PRESS_LOST, NULL);
    for (int k = 0; k < 3; k++) {
        s_rect[k] = mk(s_stack, ST_W, CARD_H, CARD_R, 0x3C4452, LV_OPA_COVER);
        lv_obj_set_style_border_width(s_rect[k], 1, 0);
        lv_obj_set_style_border_color(s_rect[k], lv_color_hex(0xFFFFFF), 0);
        lv_obj_add_flag(s_rect[k], LV_OBJ_FLAG_HIDDEN);
    }
    for (int k = 0; k < 2; k++) {
        s_pic[k] = lv_image_create(s_stack);
        lv_obj_remove_flag(s_pic[k], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_pos(s_pic[k], 0, 0);
        lv_obj_add_flag(s_pic[k], LV_OBJ_FLAG_HIDDEN);
    }
    s_clock_timer = lv_timer_create(clock_timer_cb, 1000, NULL);
    lv_timer_pause(s_clock_timer);
    s_premake = lv_timer_create(premake_cb, 60, NULL);
    lv_timer_pause(s_premake);
    lv_display_add_event_cb(lv_display_get_default(), meas_render_cb, LV_EVENT_RENDER_START, NULL);
    lv_display_add_event_cb(lv_display_get_default(), meas_render_cb, LV_EVENT_RENDER_READY, NULL);
    lv_display_add_event_cb(lv_display_get_default(), inv_cb, LV_EVENT_INVALIDATE_AREA, NULL);
    use_log("watch face: built in %d ms", (int)((esp_timer_get_time() - t0) / 1000));
}

void home_watch_init(void)
{
    nvs_handle_t n;
    uint8_t v = 0;
    if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) { nvs_get_u8(n, "home_layout", &v); nvs_close(n); }
    s_on = v == 1;
    s_home_scr = lv_screen_active();
    if (s_on) face_build();   // Pals home: nothing made until Watch is picked
    ESP_LOGI(TAG, "home screen: %s", s_on ? "Watch" : "Pals");
}

// /api/show "watchdrag": the stack flipped forward and back by itself for 4 s, every frame timed
static lv_timer_t *s_auto;
static int s_auto_step;
static void auto_cb(lv_timer_t *t)
{
    if (s_auto_step < 0) { pic(s_idx - 1); pic(s_idx + 1); meas_begin(); s_auto_step = 0; return; }
    if (!s_shown || s_auto_step >= 200) {   // 200 x 20 ms
        layout(0, 0);
        meas_end("watchdrag (4 s)");
        lv_timer_delete(t);
        s_auto = NULL;
        return;
    }
    int ph = s_auto_step % 50;   // 1 s: up over 0.5 s, back over 0.5 s, as a finger would
    float tt = ph < 25 ? ph / 25.0f : (50 - ph) / 25.0f;
    int dir = s_idx + 1 < s_n ? 1 : -1;
    layout(dir, tt);
    s_auto_step++;
}
bool home_watch_show(const char *what)
{
    if (strcmp(what, "watchdrag")) return false;
    bsp_display_lock(-1);
    bool ok = s_shown && s_n > 1 && !s_auto;
    if (ok) {
        flip_finish_now();
        s_auto_step = -1;   // the first step (LVGL's timer) makes the pictures, then the meter starts
        s_auto = lv_timer_create(auto_cb, 20, NULL);
    } else ESP_LOGW(TAG, "watchdrag: needs the face up with two cards or more (%d cards, face %s)", s_n, s_shown ? "up" : "down");
    bsp_display_unlock();
    return ok;
}
