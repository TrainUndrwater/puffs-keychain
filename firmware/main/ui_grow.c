#include "ui_grow.h"
#include "ui_grow_logic.h"
#include "ui_drain.h"
#include "ui_sheet_pull.h"
#include "ui_shot.h"
#include "use_log.h"
#include "esp_heap_caps.h"
#include "src/core/lv_obj_event_private.h"
#include "src/core/lv_obj_private.h"
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"

#define ROOM (64 * 1024)   // PSRAM left free after its picture, or none is taken

static struct { lv_obj_t *over, *cell; ui_shot_t shot; int r, k, most; } s_g;

void ui_grow_spring(void *obj, gp_apply_cb apply, gp_done_cb done, float from, float to)
{
    gp_spring(obj, apply, done, from, to, 0, UI_SHEET_RESPONSE, UI_SHEET_DAMPING);
}

static void gone_cb(lv_event_t *e)   // dropped, or its page was
{
    (void)e;
    gp_spring_stop(&s_g.k);
    ui_shot_free(&s_g.shot);
    s_g.over = s_g.cell = NULL;
}
static bool s_taking;      // its own picture isn't in its picture
static void draw_cb(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target_obj(e);
    if (lv_event_get_code(e) == LV_EVENT_COVER_CHECK) {   // what is wholly under it needn't be drawn
        lv_area_t in = s_g.shot.area;
        in.x1 += s_g.r / 3 + 1; in.x2 -= s_g.r / 3 + 1;     // (a square inside the round corners)
        in.y1 += s_g.r / 3 + 1; in.y2 -= s_g.r / 3 + 1;
        if (o == s_g.over && s_g.shot.n && !s_taking && lv_area_is_in(lv_event_get_cover_area(e), &in, 0)) lv_event_set_cover_res(e, LV_COVER_RES_COVER);
        return;
    }
    lv_layer_t *l = lv_event_get_layer(e);
    if (o != s_g.over || !s_g.shot.n || s_taking || !l || !l->draw_buf || l->color_format != LV_COLOR_FORMAT_RGB565) return;
    lv_area_t c;
    if (!lv_area_intersect(&c, &l->_clip_area, &o->coords) || !lv_area_intersect(&c, &c, &l->buf_area) || !ui_layer_drain(l, "grow")) return;
    const lv_area_t *a = &s_g.shot.area;
    const lv_draw_buf_t *b = s_g.shot.band[0];
    ui_grow_blit((uint16_t *)l->draw_buf->data, (int)l->draw_buf->header.stride / 2, l->buf_area.x1, l->buf_area.y1, c.x1, c.y1, c.x2, c.y2,
                 (const uint16_t *)b->data, (int)b->header.stride / 2, a->x1, a->y1, lv_area_get_width(a), lv_area_get_height(a), s_g.r, s_g.k);
}
static void size_apply(void *o, int32_t v)
{
    (void)o;
    if (v < UI_GROW_ONE) v = UI_GROW_ONE;   // never smaller: the cell itself is under it
    if (v > s_g.most) v = s_g.most;         // nor past the glass
    if (v == s_g.k) return;
    s_g.k = v;
    if (s_g.over) lv_obj_invalidate(s_g.over);
}
void ui_grow_give(float size)
{
    if (!s_g.over || s_g.most == UI_GROW_ONE) return;
    gp_spring_stop(&s_g.k);
    size_apply(NULL, (int32_t)(s_g.most * size + 0.5f));
}
static void back_done(void *o) { (void)o; ui_grow_drop(); }

bool ui_grow_up(void) { return s_g.over != NULL; }
void ui_grow_drop(void) { if (s_g.over) lv_obj_delete(s_g.over); }
void ui_grow_release(void)
{
    if (s_g.over) ui_grow_spring(&s_g.k, size_apply, back_done, s_g.k, UI_GROW_ONE);
}
static bool take(ui_shot_t *s, lv_obj_t *cell)
{
    const int32_t r = lv_obj_get_style_radius(cell, 0);
    lv_obj_t *from = cell;
    while (lv_obj_get_style_bg_opa(from, 0) < LV_OPA_MAX && lv_obj_get_parent(from)) from = lv_obj_get_parent(from);
    lv_obj_set_style_radius(cell, 0, 0);     // its picture is square: the corners are cut at the size it is drawn
    s_taking = true;
    const bool ok = from == cell ? ui_shot_take(s, cell, 1) : ui_shot_take_part(s, from, &cell->coords, 1);
    s_taking = false;
    lv_obj_set_style_radius(cell, r, 0);
    if (!ok) use_log("grow: no room for its picture");
    return ok;
}
void ui_grow_look(lv_obj_t *cell)
{
    if (!s_g.over || s_g.cell != cell) return;
    ui_shot_free(&s_g.shot);                 // (its memory is the next one's)
    if (take(&s_g.shot, cell)) lv_obj_invalidate(s_g.over);
    else ui_grow_drop();
}
void ui_grow_press(lv_obj_t *cell)
{
    ui_grow_drop();
    lv_obj_t *page = lv_obj_get_parent(cell);
    lv_obj_update_layout(cell);
    const int w = lv_obj_get_width(cell), h = lv_obj_get_height(cell), half = LV_MIN(w, h) / 2;
    const int32_t r = lv_obj_get_style_radius(cell, 0);
    s_g.r = r > half ? half : r;
    s_g.most = ui_grow_most(cell->coords.x1, cell->coords.y1, w, h, s_g.r);
    if (!page || s_g.most == UI_GROW_ONE || heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < (size_t)w * h * 2 + ROOM) return;
    if (!take(&s_g.shot, cell)) return;
    if (lv_area_get_width(&s_g.shot.area) != w || lv_area_get_height(&s_g.shot.area) != h) { ui_shot_free(&s_g.shot); return; }   // (a shadow round it: not one of ours)
    const int mx = (w * (s_g.most - UI_GROW_ONE) / UI_GROW_ONE) / 2 + 2, my = (h * (s_g.most - UI_GROW_ONE) / UI_GROW_ONE) / 2 + 2;
    lv_obj_t *o = lv_obj_create(page);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_size(o, w + 2 * mx, h + 2 * my);
    lv_obj_set_pos(o, lv_obj_get_x(cell) - mx, lv_obj_get_y(cell) - my);
    lv_obj_add_event_cb(o, draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(o, draw_cb, LV_EVENT_COVER_CHECK, NULL);
    lv_obj_add_event_cb(o, gone_cb, LV_EVENT_DELETE, NULL);
    s_g.over = o;
    s_g.cell = cell;
    s_g.k = UI_GROW_ONE;
    ui_grow_spring(&s_g.k, size_apply, NULL, UI_GROW_ONE, s_g.most);
}
