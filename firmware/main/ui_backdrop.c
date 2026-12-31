// The shared gradient backdrop (ui_backdrop.h). The tile arithmetic is music_band_tile
// (music_logic.c, tested on the host): the same bands Music draws.
#include "ui_backdrop.h"
#include <string.h>
#include "ui_drain.h"   // what's under it, drawn first: at most 1 s (27 Dec freezes)
#include "esp_heap_caps.h"
#include "misc/cache/instance/lv_image_cache.h"   // lv_image_cache_drop
#include "music_logic.h"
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
    if (!b->box) { b->box = box; b->w = w; } else b->more = box;
    return box;
}

bool ui_backdrop_ready(const ui_backdrop_t *b) { return b->tile[0] != NULL; }

void ui_backdrop_free(ui_backdrop_t *b)
{
    for (int i = 0; i < UI_BD_NBANDS; i++) {
        if (!b->tile[i]) continue;
        lv_image_cache_drop(&b->dsc[i]);
        heap_caps_free(b->tile[i]);
        b->tile[i] = NULL;
    }
    b->partly = false;
}

static void band_fill(ui_backdrop_t *b, int i, uint32_t tl, uint32_t tr, uint32_t bot)
{
    int rows = band_rows(i);
    lv_image_cache_drop(&b->dsc[i]);
    music_band_tile(tl, tr, bot, b->tile[i], b->w, rows, band_y(i), i ? UI_BD_BAND_H : rows, UI_BD_H, UI_BD_GLOW_Y);
}

bool ui_backdrop_fade_part(ui_backdrop_t *b, const uint32_t col[3], int part)
{
    if (!b->box || !ui_backdrop_ready(b)) return false;
    // the plain top, then the glow's bands in two halves: 184, 144 and 138 rows of screen
    const int first[UI_BD_PARTS + 1] = { 0, 1, 1 + UI_BD_NBANDS / 2, UI_BD_NBANDS };
    for (int i = first[part]; i < first[part + 1]; i++) band_fill(b, i, col[0], col[1], col[2]);
    memcpy(b->col, col, sizeof(b->col));
    b->partly = part < UI_BD_PARTS - 1;
    int last = first[part + 1] - 1;
    lv_obj_t *view[] = { b->box, b->more };
    for (int v = 0; v < 2; v++) {
        if (!view[v]) continue;
        lv_area_t a = view[v]->coords;
        a.y2 = a.y1 + band_y(last) + band_h(last) - 1;
        a.y1 += band_y(first[part]);
        lv_obj_invalidate_area(view[v], &a);
    }
    return true;
}

bool ui_backdrop_set(ui_backdrop_t *b, uint32_t tl, uint32_t tr, uint32_t bot, size_t floor)
{
    if (!b->box) return false;
    // remembered (real use, 19 Dec: Messages worked out ~70k gradient pixels in the first frame of every open)
    if (!b->partly)
        if (ui_backdrop_ready(b) && b->col[0] == tl && b->col[1] == tr && b->col[2] == bot) return true;
    if (!ui_backdrop_ready(b) && !music_bands_fit(heap_caps_get_free_size(MALLOC_CAP_SPIRAM), ui_backdrop_bytes(b->w), floor)) return false;
    for (int i = 0; i < UI_BD_NBANDS; i++)
        if (!b->tile[i] && !(b->tile[i] = heap_caps_malloc((size_t)b->w * band_rows(i) * 2, MALLOC_CAP_SPIRAM))) {
            ui_backdrop_free(b);
            return false;
        }
    for (int i = 0; i < UI_BD_NBANDS; i++) {
        int rows = band_rows(i);
        band_fill(b, i, tl, tr, bot);
        b->dsc[i] = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = (uint32_t)b->w,
                                                  .h = (uint32_t)rows, .stride = (uint32_t)b->w * 2 },
                                      .data_size = (uint32_t)(b->w * rows * 2), .data = (const uint8_t *)b->tile[i] };
    }
    b->col[0] = tl; b->col[1] = tr; b->col[2] = bot;
    b->partly = false;
    lv_obj_invalidate(b->box);
    if (b->more) lv_obj_invalidate(b->more);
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
