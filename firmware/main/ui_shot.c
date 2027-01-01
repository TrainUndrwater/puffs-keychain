// ui_shot.c: see ui_shot.h. Each band is drawn as lv_snapshot_take_to_draw_buf (LVGL 9.4) draws the whole picture,
// with the band's rows as the layer's buffer and clip.
#include "ui_shot.h"
#include <string.h>
#include "src/core/lv_obj_draw_private.h"
#include "src/core/lv_obj_private.h"
#include "src/core/lv_refr_private.h"
#include "src/display/lv_display_private.h"
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"

size_t ui_shot_band_bytes(int32_t w, int32_t h, int n)
{
    if (w <= 0 || h <= 0 || n <= 0) return 0;
    int32_t rows = (h + n - 1) / n;
    return (size_t)w * 2 * (size_t)rows;
}

int ui_shot_bands_for(int32_t w, int32_t h, size_t largest, size_t free_total, size_t floor)
{
    for (int n = 1; n <= UI_SHOT_BANDS; n++) {
        size_t piece = ui_shot_band_bytes(w, h, n) + UI_SHOT_PIECE_SLACK;
        if (piece > largest) continue;   // more, smaller bands
        size_t all = piece * (size_t)n;
        return free_total >= all + floor ? n : 0;   // (more bands take no less)
    }
    return 0;
}

// lv_snapshot_take_to_draw_buf's drawing, for the rows of `area` only
static void draw_band(lv_obj_t *obj, lv_draw_buf_t *buf, const lv_area_t *area)
{
    lv_obj_t *top = lv_refr_get_top_obj(area, obj);
    if (!top) {
        lv_draw_buf_clear(buf, NULL);
        top = obj;
    }
    lv_layer_t layer;
    lv_layer_init(&layer);
    layer.draw_buf = buf;
    layer.buf_area = *area;
    layer.color_format = LV_COLOR_FORMAT_RGB565;
    layer._clip_area = *area;
    layer.phy_clip_area = *area;

    lv_display_t *old = lv_refr_get_disp_refreshing();
    lv_display_t *disp = lv_obj_get_display(obj);
    lv_layer_t *old_head = disp->layer_head;
    disp->layer_head = &layer;
    lv_refr_set_disp_refreshing(disp);

    if (top == obj) lv_obj_redraw(&layer, top);
    else {
        lv_obj_refr(&layer, top);
        lv_obj_t *parent = lv_obj_get_parent(top), *border = top;
        while (parent && border != obj) {   // what's over it, up to the object
            bool go = false;
            for (uint32_t i = 0; i < lv_obj_get_child_count(parent); i++) {
                lv_obj_t *c = parent->spec_attr->children[i];
                if (!go) go = c == border;
                else lv_obj_refr(&layer, c);
            }
            lv_obj_send_event(parent, LV_EVENT_DRAW_POST_BEGIN, &layer);
            lv_obj_send_event(parent, LV_EVENT_DRAW_POST, &layer);
            lv_obj_send_event(parent, LV_EVENT_DRAW_POST_END, &layer);
            border = parent;
            parent = lv_obj_get_parent(parent);
        }
    }
    while (layer.draw_task_head) {
        lv_draw_dispatch_wait_for_request();
        lv_draw_dispatch();
    }
    disp->layer_head = old_head;
    lv_refr_set_disp_refreshing(old);
}

bool ui_shot_take(ui_shot_t *s, lv_obj_t *obj, int bands)
{
    lv_area_t a;
    lv_obj_update_layout(obj);
    int32_t ext = lv_obj_get_ext_draw_size(obj);
    lv_obj_get_coords(obj, &a);
    lv_area_increase(&a, ext, ext);
    return ui_shot_take_part(s, obj, &a, bands);
}
bool ui_shot_take_part(ui_shot_t *s, lv_obj_t *obj, const lv_area_t *part, int bands)
{
    memset(s, 0, sizeof(*s));
    if (bands < 1 || bands > UI_SHOT_BANDS) return false;
    s->area = *part;
    int32_t w = lv_area_get_width(&s->area), h = lv_area_get_height(&s->area);
    if (w <= 0 || h <= 0) return false;
again:
    s->band_h = (h + bands - 1) / bands;
    for (int i = 0; i < bands; i++) {   // all the memory first: no half picture
        int32_t rows = h - i * s->band_h < s->band_h ? h - i * s->band_h : s->band_h;
        if (rows <= 0) break;
        s->band[i] = lv_draw_buf_create(w, rows, LV_COLOR_FORMAT_RGB565, 0);
        if (!s->band[i]) {   // free memory in pieces: the largest took one, not the next (31 Dec: 1,045 KB free, a slide drawn live): smaller ones
            const lv_area_t at = s->area;
            ui_shot_free(s);
            if (++bands > UI_SHOT_BANDS) return false;
            s->area = at;
            goto again;
        }
        s->n = i + 1;
    }
    for (int i = 0; i < s->n; i++) {
        lv_area_t a = s->area;
        a.y1 = s->area.y1 + i * s->band_h;
        a.y2 = a.y1 + (int32_t)s->band[i]->header.h - 1;
        draw_band(obj, s->band[i], &a);
    }
    return true;
}

void ui_shot_free(ui_shot_t *s)
{
    for (int i = 0; i < UI_SHOT_BANDS; i++)
        if (s->band[i]) lv_draw_buf_destroy(s->band[i]);
    memset(s, 0, sizeof(*s));
}

const uint8_t *ui_shot_row(const ui_shot_t *s, int32_t y)
{
    if (!s->n || y < 0 || s->band_h <= 0) return NULL;
    int i = (int)(y / s->band_h);
    if (i >= s->n || !s->band[i]) return NULL;
    int32_t r = y - i * s->band_h;
    if (r >= (int32_t)s->band[i]->header.h) return NULL;
    return s->band[i]->data + (size_t)r * s->band[i]->header.stride;
}
