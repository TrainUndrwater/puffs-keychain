// draw_wait.c: see draw_wait.h
#include "draw_wait.h"
#include <string.h>
#include "core/lv_obj_class_private.h"
#include "src/core/lv_obj_private.h"
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"
#include "draw_wait_logic.h"
#include "use_log.h"

#define TICK_MS 16          // under LVGL's own 20 ms, so each frame it draws has a new step
#define REST_MS 200         // out of view: only a look
// A widget of its own class, not a plain box with a draw hook: the row pictures (ui_cache.c) only vouch for plain ones,
// and would hold this one still
static void ctor(const lv_obj_class_t *c, lv_obj_t *o);
static void dtor(const lv_obj_class_t *c, lv_obj_t *o);
static void event(const lv_obj_class_t *c, lv_event_t *e);
typedef struct {
    lv_obj_t obj;
    lv_timer_t *timer;
    bool (*seen)(void);
    int r, by, ry;              // the bubble's corners; the badge's top; the bar's
    int bar0, bar1, px;         // the bar, per mille: from, to (since bar_t); its white px drawn
    uint32_t bar_t, bar_at;     // (its last step)
    int most, back;             // the furthest it was drawn, px; how often it went back
    int tiles;                  // turns come so far
    uint32_t born[DW_N];        // by turn: when it came
    uint32_t now, moved;        // the time drawn; how long the pencil has moved (it waits while out of view)
    uint32_t step, drawn;       // steps taken; the last one that reached a frame
    uint32_t frames, view_ms, last, worst;
    bool on, away;
} wait_t;
static const lv_obj_class_t wait_class = { .base_class = &lv_obj_class, .constructor_cb = ctor, .destructor_cb = dtor,
                                           .event_cb = event, .instance_size = sizeof(wait_t), .name = "draw_wait" };

static void cell_area(const wait_t *w, int i, lv_area_t *a)   // on the screen
{
    int W = lv_area_get_width(&w->obj.coords), H = lv_area_get_height(&w->obj.coords), x = i % DW_NX, y = i / DW_NX;
    a->x1 = w->obj.coords.x1 + x * W / DW_NX;
    a->x2 = w->obj.coords.x1 + (x + 1) * W / DW_NX - 1;
    a->y1 = w->obj.coords.y1 + y * H / DW_NY;
    a->y2 = w->obj.coords.y1 + (y + 1) * H / DW_NY - 1;
}
static void badge_area(const wait_t *w, lv_area_t *a)
{
    a->x1 = w->obj.coords.x1 + (lv_area_get_width(&w->obj.coords) - DW_BADGE) / 2;
    a->y1 = w->obj.coords.y1 + w->by;
    a->x2 = a->x1 + DW_BADGE - 1;
    a->y2 = a->y1 + DW_BADGE - 1;
}

static void bar_area(const wait_t *w, lv_area_t *a)
{
    a->x1 = w->obj.coords.x1 + DW_BAR_X;
    a->x2 = a->x1 + DW_BAR_W - 1;
    a->y1 = w->obj.coords.y1 + w->ry;
    a->y2 = a->y1 + DW_BAR_H - 1;
}
static void bar_step(wait_t *w, uint32_t now)   // redraws only what it grew by, and the round end it had
{
    int px = dw_bar_px(dw_bar_at(w->bar0, w->bar1, (int)(now - w->bar_t)));
    if (px == w->px) return;
    if (px < w->px) w->back++;
    if (px > w->most) w->most = px;
    lv_area_t a;
    bar_area(w, &a);
    int lo = px < w->px ? px : w->px, hi = px < w->px ? w->px : px;
    a.x2 = a.x1 + hi - 1;
    a.x1 += lo > DW_BAR_H ? lo - DW_BAR_H : 0;
    w->px = px;
    lv_obj_invalidate_area(&w->obj, &a);
}

static void tick(lv_timer_t *t)
{
    wait_t *w = lv_timer_get_user_data(t);
    lv_obj_t *o = &w->obj;
    bool on = w->on && lv_obj_is_visible(o) && (!w->seen || w->seen());
    lv_timer_set_period(t, on ? TICK_MS : REST_MS);
    uint32_t now = lv_tick_get(), dt = now - w->now;
    if (!on) { w->last = 0; w->now = now; w->away = true; return; }
    if (dt > REST_MS) dt = 0;   // (held up: the pencil goes on from where it was)
    if (w->away) {   // back in view: the tiles that came meanwhile, once
        w->away = false;
        lv_obj_invalidate(o);
    }
    lv_area_t a;
    for (int i = 0; i < DW_N; i++) {   // the tiles easing in, their last step included
        int k = dw_order(i);
        if (k >= w->tiles || (int32_t)(now - w->born[k]) < 0 || (int32_t)(w->now - w->born[k]) > DW_TILE_MS) continue;
        cell_area(w, i, &a);
        lv_obj_invalidate_area(o, &a);
    }
    if (now - w->bar_at >= 100) { w->bar_at = now; bar_step(w, now); }
    w->now = now;
    w->moved += dt;
    w->view_ms += dt;
    w->step++;
    badge_area(w, &a);
    lv_obj_invalidate_area(o, &a);
}

static void draw(wait_t *w, lv_layer_t *layer)
{
    lv_area_t clip = layer->_clip_area, a, c;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_opa = LV_OPA_COVER;
    for (int i = 0; i < DW_N; i++) {
        int k = dw_order(i);
        if (k >= w->tiles) continue;
        cell_area(w, i, &a);
        if (!lv_area_intersect(&c, &a, &clip)) continue;
        d.bg_color = lv_color_hex(dw_tile_rgb(i, (int32_t)(w->now - w->born[k])));
        bool corner = (i % DW_NX == 0 || i % DW_NX == DW_NX - 1) && (i / DW_NX == 0 || i / DW_NX == DW_NY - 1);
        if (corner) {   // the bubble's own round corner: all of its shape, cut to this tile
            d.radius = w->r;
            layer->_clip_area = c;
            lv_draw_rect(layer, &d, &w->obj.coords);
            layer->_clip_area = clip;
            d.radius = 0;
        } else lv_draw_rect(layer, &d, &a);
    }
    bar_area(w, &a);
    if (lv_area_intersect(&c, &a, &clip)) {
        d.radius = LV_RADIUS_CIRCLE;
        d.bg_color = lv_color_white();
        d.bg_opa = 56;          // 22%
        lv_draw_rect(layer, &d, &a);
        d.bg_opa = LV_OPA_COVER;
        a.x2 = a.x1 + w->px - 1;
        if (w->px > 0) lv_draw_rect(layer, &d, &a);
    }
    badge_area(w, &a);
    if (!lv_area_intersect(&c, &a, &clip)) return;
    if (w->step != w->drawn) {   // a new step on its way to the glass (once a frame, whatever the strips)
        w->drawn = w->step;
        w->frames++;
        if (w->last && w->now - w->last > w->worst) w->worst = w->now - w->last;
        w->last = w->now;
    }
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_color = lv_color_hex(DW_C_BADGE);
    lv_draw_rect(layer, &d, &a);
    int cx = a.x1 + DW_BADGE / 2, cy = a.y1 + DW_BADGE / 2, dx, dy, n, opa;
    dw_pencil(w->moved, &dx, &dy, &n, &opa);
    if (opa > 4 && n > 0) {
        lv_draw_line_dsc_t l;
        lv_draw_line_dsc_init(&l);
        l.color = lv_color_mix(lv_color_white(), lv_color_hex(DW_C_BADGE), (uint8_t)opa);   // (a solid colour: no darker joints)
        l.width = 2;
        float x, y;
        dw_trail_pt(0, &x, &y);
        l.p1.x = cx + (lv_value_precise_t)x; l.p1.y = cy + (lv_value_precise_t)y;
        for (int k = 2; k <= n; k += 2) {
            dw_trail_pt(k, &x, &y);
            l.p2.x = cx + (lv_value_precise_t)x; l.p2.y = cy + (lv_value_precise_t)y;
            lv_draw_line(layer, &l);
            l.p1 = l.p2;
        }
    }
    lv_draw_label_dsc_t t;
    lv_draw_label_dsc_init(&t);
    t.font = &lv_font_montserrat_22;
    t.color = lv_color_white();
    t.text = LV_SYMBOL_EDIT;
    t.text_static = true;
    t.align = LV_TEXT_ALIGN_CENTER;
    int fh = lv_font_get_line_height(t.font);
    lv_area_t p = { .x1 = cx - 20 + ((dx + 8) >> 4), .y1 = cy - fh / 2 + ((dy + 8) >> 4) };
    p.x2 = p.x1 + 39;
    p.y2 = p.y1 + fh - 1;
    lv_draw_label(layer, &t, &p);
}

static void event(const lv_obj_class_t *c, lv_event_t *e)
{
    (void)c;
    if (lv_obj_event_base(&wait_class, e) != LV_RESULT_OK) return;
    if (lv_event_get_code(e) == LV_EVENT_DRAW_MAIN) draw((wait_t *)lv_event_get_current_target(e), lv_event_get_layer(e));
}
static void ctor(const lv_obj_class_t *c, lv_obj_t *o)
{
    (void)c;
    wait_t *w = (wait_t *)o;
    w->on = true;
    w->now = lv_tick_get();
    w->timer = lv_timer_create(tick, TICK_MS, w);
}
static void fps_line(wait_t *w)
{
    if (w->view_ms >= 1000)
        use_log("drawing wait: %.1f fps (%u frames in %u ms in view, the longest gap %u ms); bar to %d of %d px, back %d times", w->frames * 1000.0f / w->view_ms,
                (unsigned)w->frames, (unsigned)w->view_ms, (unsigned)w->worst, w->most, DW_BAR_W, w->back);
    w->frames = w->view_ms = w->worst = w->last = 0;
    w->most = w->back = 0;
}
static void dtor(const lv_obj_class_t *c, lv_obj_t *o)
{
    (void)c;
    wait_t *w = (wait_t *)o;
    fps_line(w);
    if (w->timer) lv_timer_delete(w->timer);
    w->timer = NULL;
}

lv_obj_t *draw_wait_make(lv_obj_t *parent, int w, int h, int r, bool (*seen)(void))
{
    lv_obj_t *o = lv_obj_class_create_obj(&wait_class, parent);
    if (!o) return NULL;
    lv_obj_class_init_obj(o);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(o, w, h);
    ((wait_t *)o)->r = r;
    ((wait_t *)o)->seen = seen;
    return o;
}
void draw_wait_place(lv_obj_t *o, int badge_y, int bar_y)
{
    wait_t *w = (wait_t *)o;
    if (w->by == badge_y && w->ry == bar_y) return;
    w->by = badge_y;
    w->ry = bar_y;
    lv_obj_invalidate(o);
}
void draw_wait_progress(lv_obj_t *o, int permille)
{
    wait_t *w = (wait_t *)o;
    int n = dw_tiles(permille);
    if (permille <= 0) {   // from the start
        w->on = true;
        w->moved = 0;
        if (w->tiles || w->px) lv_obj_invalidate(o);
        w->tiles = w->bar0 = w->bar1 = w->px = 0;
        lv_timer_set_period(w->timer, TICK_MS);
        return;
    }
    uint32_t t = lv_tick_get();
    w->bar0 = dw_bar_at(w->bar0, w->bar1, (int)(t - w->bar_t));   // on from where it stands
    w->bar1 = permille > w->bar0 ? permille : w->bar0;
    w->bar_t = t;
    // several at once (Messages opened late, a short wait): one after another, not all together
    uint32_t at = lv_tick_get();
    if (w->tiles && (int32_t)(w->born[w->tiles - 1] + 60 - at) > 0) at = w->born[w->tiles - 1] + 60;
    for (; w->tiles < n; w->tiles++, at += 60) w->born[w->tiles] = at;
}
void draw_wait_stop(lv_obj_t *o)
{
    wait_t *w = (wait_t *)o;
    if (!w->on) return;
    w->on = false;
    fps_line(w);
}
