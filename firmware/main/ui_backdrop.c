// The shared gradient backdrop (ui_backdrop.h). The tile arithmetic is music_band_tile
// (music_logic.c, tested on the host): the same bands Music draws.
#include "ui_backdrop.h"
#include <string.h>
#include "ui_drain.h"   // what's under it, drawn first: at most 1 s (27 Dec freezes)
#include "esp_heap_caps.h"
#include "misc/cache/instance/lv_image_cache.h"   // lv_image_cache_drop
#include "music_logic.h"
#include "ui_blend.h"
#include "src/core/lv_obj_private.h"
#include "src/core/lv_obj_event_private.h"   // lv_cover_check_info_t: an opaque box says COVER over the base class
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"

static int band_y(int i) { return i ? UI_BD_GLOW_Y + (i - 1) * UI_BD_BAND_H : 0; }
static int band_rows(int i) { return i ? UI_BD_ROWS_B : UI_BD_ROWS; }
static int band_h(int i)
{
    int y = band_y(i), e = i ? y + UI_BD_BAND_H : UI_BD_GLOW_Y;
    return (e < UI_BD_H ? e : UI_BD_H) - y;
}

size_t ui_backdrop_bytes(int w)
{
    size_t all = 0;
    for (int i = 0; i < UI_BD_NBANDS; i++) all += (size_t)w * band_rows(i) * 2;
    return all;
}

// Which band a screen row (0 = the box's top) is in
static int band_of(int y) { return y < UI_BD_GLOW_Y ? 0 : 1 + (y - UI_BD_GLOW_Y) / UI_BD_BAND_H; }

static void band_fill(ui_backdrop_t *b, int i, const uint32_t c[3])
{
    int rows = band_rows(i);
    uint32_t tl = c[0], tr = c[1], bot = c[2];
    lv_image_cache_drop(&b->dsc[i]);
    music_band_tile(tl, tr, bot, b->tile[i], b->w, rows, band_y(i), i ? UI_BD_BAND_H : rows, UI_BD_H, UI_BD_GLOW_Y);
}

// A fade's rows, worked out in the strip: the picture its tiles would hold, but that a band's rows share one height of the
// glow (its middle's: under a sixteenth of a step of 5 bits from their own). They repeat every 4 (the dither's period; the
// top has no glow), so all but a band's first 4 in a strip are copies from 4 rows up
static void live_rows(const ui_backdrop_t *b, const lv_area_t *c, int box_x, int box_y, uint8_t *d, uint32_t stride)
{
    const int n = c->x2 - c->x1 + 1, x0 = c->x1 - box_x;
    for (int y = c->y1 - box_y, last = c->y2 - box_y, i, end; y <= last && (i = band_of(y)) < UI_BD_NBANDS; y = end + 1) {
        end = LV_MIN(last, band_y(i) + band_h(i) - 1);   // this band's rows in the strip
        const int f = ui_blend_rise(i ? band_y(i) + UI_BD_BAND_H / 2 : 0, UI_BD_H, UI_BD_GLOW_Y), rows = end - y + 1;
        if (rows < 4 || !ui_blend_rows4(b->col[0], b->col[1], b->col[2], (uint16_t *)d, stride, b->w, x0, n, f, y))
            for (int k = 0; k < rows && k < 4; k++)
                ui_blend_row(b->col[0], b->col[1], b->col[2], (uint16_t *)(d + (size_t)k * stride), b->w, x0, n, f, y + k);
        for (int k = 4; k < rows; k++) lv_memcpy(d + (size_t)k * stride, d + (size_t)(k - 4) * stride, (size_t)n * 2);
        d += (size_t)rows * stride;
    }
}

static void draw_cb(lv_event_t *e)
{
    ui_backdrop_t *b = lv_event_get_user_data(e);
    lv_obj_t *box = lv_event_get_current_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    if (!ui_backdrop_ready(b)) return;
    lv_area_t c;
    if (!lv_area_intersect(&c, &box->coords, &layer->_clip_area)) return;
    if (layer->color_format == LV_COLOR_FORMAT_RGB565 && layer->draw_buf && layer->opa >= LV_OPA_MAX) {
        // the screen's own strip: once what was asked for before is drawn (at once, there is no
        // draw thread: LV_OS_NONE), each row is one copy from its band's tile
        if (!ui_layer_drain(layer, "backdrop")) return;
        if (!lv_area_intersect(&c, &c, &layer->buf_area)) return;
        uint32_t stride = layer->draw_buf->header.stride;
        b->drawn = true;
        if (b->live) {
            live_rows(b, &c, box->coords.x1, box->coords.y1, layer->draw_buf->data + (size_t)(c.y1 - layer->buf_area.y1) * stride +
                      (size_t)(c.x1 - layer->buf_area.x1) * 2, stride);
            return;
        }
        for (int32_t y = c.y1; y <= c.y2; y++) {
            int by = y - box->coords.y1, i = band_of(by);
            if (i >= UI_BD_NBANDS) break;
            const uint16_t *src = b->tile[i] + (size_t)((by - band_y(i)) % band_rows(i)) * b->w + (c.x1 - box->coords.x1);
            uint8_t *d = layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * stride + (size_t)(c.x1 - layer->buf_area.x1) * 2;
            lv_memcpy(d, src, (size_t)(c.x2 - c.x1 + 1) * 2);
        }
        return;
    }
    // any other layer (a see-through or transformed parent's): LVGL tiles each band itself
    b->drawn = true;
    if (b->live) {   // (in a fade: from tiles with its colours of now; its end's go in again)
        for (int i = 0; i < UI_BD_NBANDS; i++) band_fill(b, i, b->col);
        b->filled = 0;
    }
    for (int i = 0; i < UI_BD_NBANDS; i++) {
        lv_area_t a = { box->coords.x1, box->coords.y1 + band_y(i), box->coords.x2, box->coords.y1 + band_y(i) + band_h(i) - 1 };
        if (a.y2 < c.y1 || a.y1 > c.y2) continue;
        lv_draw_image_dsc_t d;
        lv_draw_image_dsc_init(&d);
        d.src = &b->dsc[i];
        d.tile = 1;
        d.image_area = a;
        lv_draw_image(layer, &d, &a);
    }
}

// The bands are opaque and fill the box: tell LVGL so, and it starts drawing a strip from here,
// skipping all that is under it (perf, 19 Dec: Messages pulled down over the Watch face drew the
// whole face under the sheet each frame, 10 fps against 25 over the pal)
static void cover_cb(lv_event_t *e)
{
    ui_backdrop_t *b = lv_event_get_user_data(e);
    lv_obj_t *box = lv_event_get_current_target(e);
    lv_cover_check_info_t *info = lv_event_get_param(e);
    if (info->res == LV_COVER_RES_MASKED || !ui_backdrop_ready(b)) return;
    if (!lv_area_is_in(lv_event_get_cover_area(e), &box->coords, 0)) return;
    if (lv_obj_get_style_opa_recursive(box, LV_PART_MAIN) < LV_OPA_MAX) return;
    info->res = LV_COVER_RES_COVER;   // (lv_event_set_cover_res only ever raises it, from the box's see-through bg)
}

// A view's screen is deleted once its app has closed (nav.c apps_free): the bands aren't told to draw on it again
static void view_gone_cb(lv_event_t *e)
{
    ui_backdrop_t *b = lv_event_get_user_data(e);
    lv_obj_t *box = lv_event_get_current_target(e);
    if (b->more == box) b->more = NULL;
    if (b->box == box) { b->box = b->more; b->more = NULL; }
}

lv_obj_t *ui_backdrop_create(ui_backdrop_t *b, lv_obj_t *parent, int w)
{
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, w, UI_BD_H);
    lv_obj_set_pos(box, 0, 0);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(box, draw_cb, LV_EVENT_DRAW_MAIN, b);
    lv_obj_add_event_cb(box, cover_cb, LV_EVENT_COVER_CHECK, b);
    lv_obj_add_event_cb(box, view_gone_cb, LV_EVENT_DELETE, b);
    if (!b->box) { b->box = box; b->w = w; } else b->more = box;
    return box;
}

bool ui_backdrop_ready(const ui_backdrop_t *b) { return b->tile[0] != NULL; }

static void fade_stop(ui_backdrop_t *b)
{
    if (b->fade) lv_timer_delete(b->fade);
    b->fade = NULL;
}

void ui_backdrop_free(ui_backdrop_t *b)
{
    fade_stop(b);
    for (int i = 0; i < UI_BD_NBANDS; i++) {
        if (!b->tile[i]) continue;
        lv_image_cache_drop(&b->dsc[i]);
        heap_caps_free(b->tile[i]);
        b->tile[i] = NULL;
    }
    b->live = false;
}

static void show(ui_backdrop_t *b)
{
    if (b->box) lv_obj_invalidate(b->box);
    if (b->more) lv_obj_invalidate(b->more);
}

void ui_backdrop_slabs(ui_backdrop_t *b, const int16_t *cut, int cuts, uint16_t busy)
{
    b->cut = cut;
    b->cuts = (int8_t)cuts;
    b->busy = busy;
}

static bool lags(const uint32_t a[3], const uint32_t c[3])   // further apart than UI_BD_LAG in any of the nine
{
    for (int i = 0; i < 3; i++)
        for (int sh = 0; sh <= 16; sh += 8)
            if (LV_ABS(ui_blend_ch(a[i], sh) - ui_blend_ch(c[i], sh)) > UI_BD_LAG) return true;
    return false;
}

static void show_step(ui_backdrop_t *b)   // a step of a fade
{
    const bool all = !b->cuts || lags(b->was, b->col);
    b->f.whole += all;
    if (!b->cuts) { show(b); return; }
    if (all) memcpy(b->was, b->col, sizeof(b->was));
    for (int k = 0; k < b->cuts; k++) {
        if (!all && (b->busy >> k & 1)) continue;
        const int y = b->box->coords.y1;
        const lv_area_t a = { b->box->coords.x1, y + b->cut[k], b->box->coords.x2, y + (k + 1 < b->cuts ? b->cut[k + 1] : UI_BD_H) - 1 };
        lv_obj_invalidate_area(b->box, &a);
    }
    if (b->more) lv_obj_invalidate(b->more);
}

const uint32_t *ui_backdrop_to(const ui_backdrop_t *b) { return b->fade ? b->to : b->col; }

#define FADE_LOOK_MS 5     // under a frame: each refresh finds the step of its own moment (this timer runs before LVGL's own)
#define FADE_CAP_MS  100   // a stall is no jump
static void fade_cb(lv_timer_t *t)
{
    ui_backdrop_t *b = lv_timer_get_user_data(t);
    const uint32_t now = lv_tick_get(), dt = now - b->last;
    b->last = now;
    if (b->asked && b->drawn) {
        const int d = (int)(now - b->ask_at);
        b->asked = false;
        b->seen_at = now;
        b->f.frames++;
        b->f.busy += d;
        if (d > b->f.slowest) b->f.slowest = d;
    }
    if (b->covered && b->covered()) {
        b->asked = false;
        b->f.held += (int)dt;
        return;
    }
    b->f.ms += dt > FADE_CAP_MS ? FADE_CAP_MS : (int)dt;
    const bool end = b->f.ms >= b->len;
    const int k = end ? 1024 : (int)lv_cubic_bezier(b->f.ms * 1024 / b->len, LV_BEZIER_VAL_FLOAT(0.42), 0, LV_BEZIER_VAL_FLOAT(0.58), 1024);
    uint32_t c[3];
    for (int i = 0; i < 3; i++) c[i] = music_fade_mix(b->from[i], b->to[i], k);
    if (memcmp(c, b->col, sizeof(c))) {
        memcpy(b->col, c, sizeof(c));
        b->live = true;
        // not drawn since the last step: that one is still to come and takes these colours, or something opaque is over it
        // and nothing needs drawing
        if (b->drawn || end) {
            b->drawn = false;
            b->asked = true;
            b->ask_at = b->f.frames && now - b->seen_at <= 2 * FADE_LOOK_MS ? b->seen_at : now;   // frame to frame, but for a wait for the colours to change
            if (end) b->f.whole++; else show_step(b);
            if (b->filled < UI_BD_NBANDS) band_fill(b, b->filled++, b->to);
        }
    }
    if (!end) return;
    while (b->filled < UI_BD_NBANDS) band_fill(b, b->filled++, b->to);
    b->live = false;
    show(b);   // from the tiles, all of it, also when its last colours had come before its time was up
    fade_stop(b);
    if (b->asked) b->f.frames++;   // (the last one, about to be drawn)
    b->asked = false;
    if (b->done) b->done(&b->f);
}

bool ui_backdrop_fade(ui_backdrop_t *b, const uint32_t to[3], int ms, bool (*covered)(void), void (*done)(const ui_bd_faded_t *f))
{
    if (!b->box || !ui_backdrop_ready(b) || !memcmp(to, ui_backdrop_to(b), sizeof(b->to))) return false;
    if (!b->fade) {
        if (!(b->fade = lv_timer_create(fade_cb, FADE_LOOK_MS, b))) return false;
        memcpy(b->was, b->col, sizeof(b->was));   // (from the middle of another: its busy slabs may still be behind)
    }
    memcpy(b->from, b->col, sizeof(b->from));
    memcpy(b->to, to, sizeof(b->to));
    b->live = true;   // from here the tiles are the end's, bit by bit
    b->filled = 0;
    b->drawn = true;
    b->asked = false;
    b->last = lv_tick_get();
    b->len = ms > 0 ? ms : 1;
    b->f = (ui_bd_faded_t){ 0 };
    b->covered = covered;
    b->done = done;
    return true;
}

bool ui_backdrop_set(ui_backdrop_t *b, uint32_t tl, uint32_t tr, uint32_t bot, size_t floor)
{
    if (!b->box) return false;
    fade_stop(b);
    // remembered (real use, 19 Dec: Messages worked out ~70k gradient pixels in the first frame of every open)
    if (!b->live)
        if (ui_backdrop_ready(b) && b->col[0] == tl && b->col[1] == tr && b->col[2] == bot) return true;
    if (!ui_backdrop_ready(b) && !music_bands_fit(heap_caps_get_free_size(MALLOC_CAP_SPIRAM), ui_backdrop_bytes(b->w), floor)) return false;
    for (int i = 0; i < UI_BD_NBANDS; i++)
        if (!b->tile[i] && !(b->tile[i] = heap_caps_malloc((size_t)b->w * band_rows(i) * 2, MALLOC_CAP_SPIRAM))) {
            ui_backdrop_free(b);
            return false;
        }
    for (int i = 0; i < UI_BD_NBANDS; i++) {
        int rows = band_rows(i);
        band_fill(b, i, (const uint32_t[3]){ tl, tr, bot });
        b->dsc[i] = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = (uint32_t)b->w,
                                                  .h = (uint32_t)rows, .stride = (uint32_t)b->w * 2 },
                                      .data_size = (uint32_t)(b->w * rows * 2), .data = (const uint8_t *)b->tile[i] };
    }
    b->col[0] = tl; b->col[1] = tr; b->col[2] = bot;
    b->live = false;
    show(b);
    return true;
}

static void shadow_cb(lv_event_t *e)
{
    lv_obj_t *l = lv_event_get_current_target(e);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_REFR_EXT_DRAW_SIZE) {
        lv_event_set_ext_draw_size(e, UI_BD_SHADOW_DY);
        return;
    }
    const char *text = lv_label_get_text(l);
    if (!text || !text[0]) return;
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    lv_obj_init_draw_label_dsc(l, LV_PART_MAIN, &d);   // the label's own font, spacing and alignment
    d.text = text;
    d.color = lv_color_black();
    d.opa = (lv_opa_t)((uint32_t)d.opa * UI_BD_SHADOW_OPA / 255);
    lv_area_t a;
    lv_obj_get_content_coords(l, &a);
    a.y1 += UI_BD_SHADOW_DY;
    a.y2 += UI_BD_SHADOW_DY;
    lv_draw_label(lv_event_get_layer(e), &d, &a);
}

void ui_backdrop_text_shadow(lv_obj_t *label)
{
    lv_obj_add_event_cb(label, shadow_cb, LV_EVENT_DRAW_MAIN_BEGIN, NULL);
    lv_obj_add_event_cb(label, shadow_cb, LV_EVENT_REFR_EXT_DRAW_SIZE, NULL);
    lv_obj_refresh_ext_draw_size(label);
}
