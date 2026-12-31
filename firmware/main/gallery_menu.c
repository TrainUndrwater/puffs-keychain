// See gallery_menu.h. The card is a picture of its own size, made once: only its place and its opacity move.
#include "gallery_menu.h"
#include "gallery_logic.h"
#include "gesture_physics.h"
#include "press_force.h"
#include "ui_drain.h"
#include <math.h>
#include "ui_motion_curve.h"
#include "ui_press.h"
#include "use_log.h"
#include "esp_heap_caps.h"
#include "misc/cache/instance/lv_image_cache.h"
#include "src/core/lv_obj_private.h"
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"

LV_FONT_DECLARE(inter_semibold_26);
LV_FONT_DECLARE(inter_semibold_22);

#define IN_MS    300
#define AWAY_MS  200
#define DIM      199              // 78%
#define BTN_Y    334
#define UNDO_Y   340
#define UNDO_H   56
#define LINE_W   152

static gallery_menu_t s_m;
static lv_obj_t *s_all, *s_card, *s_btn;
static lv_image_dsc_t s_dsc;
static int s_v;                   // 0: where the drawing is, 256: the menu at rest
static bool s_leaving, s_deleted;
static uint32_t s_landed;         // lv_tick, 0: not yet
static uint32_t s_t0, s_frames;
static lv_point_t s_p0;
static bool s_mine;               // this press may delete

static void frame_cb(lv_event_t *e) { (void)e; if (s_all) s_frames++; }
static void meter(void) { s_t0 = lv_tick_get(); s_frames = 0; }
static void meter_say(const char *what)
{
    uint32_t ms = lv_tick_elaps(s_t0);
    use_log("gallery: menu %s %.1f fps (%u frames in %u ms)", what, ms ? s_frames * 1000.0f / ms : 0.0f, (unsigned)s_frames, (unsigned)ms);
}
// The card moves by a spring (press_force.h): v 1000 is where the finger pressed it to, 0 the menu; it goes a little past 0 once. While
// it moves its picture is drawn here, at the size it has; the dimming goes in steps, each the whole grid again
static float s_z;                 // the spring's
static bool s_moving;
static int s_dim = -1;
static const uint16_t *pic(int *side)
{
    if (s_m.card) { *side = GALLERY_CARD; return s_m.card; }
    *side = GALLERY_TILE;
    return s_m.small ? (const uint16_t *)s_m.small->data : NULL;
}
static void card_draw(lv_event_t *e)
{
    int side;
    const uint16_t *px = pic(&side);
    lv_layer_t *l = lv_event_get_layer(e);
    if (!s_moving || !px || !l || !l->draw_buf || l->color_format != LV_COLOR_FORMAT_RGB565) return;
    lv_event_stop_processing(e);
    const lv_area_t *o = &s_card->coords;
    lv_area_t c;
    if (!lv_area_intersect(&c, &l->_clip_area, o) || !lv_area_intersect(&c, &c, &l->buf_area) || !ui_layer_drain(l, "gallery")) return;
    const int w = lv_area_get_width(o);
    gallery_zoom((uint16_t *)l->draw_buf->data, (int)l->draw_buf->header.stride / 2, l->buf_area.x1, l->buf_area.y1, c.x1, c.y1, c.x2, c.y2, px, side,
                 o->x1, o->y1, w, GALLERY_CARD_R * w / GALLERY_CARD);
}
static void card_at(int cx, int cy, int size)
{
    lv_obj_set_size(s_card, size, size);
    lv_obj_set_pos(s_card, cx - size / 2, cy - size / 2);
}
static void dim(int to)
{
    if (s_m.dark || to == s_dim) return;
    s_dim = to;
    lv_obj_set_style_bg_opa(s_all, (lv_opa_t)to, 0);
}
static void put(void *o, int32_t v)
{
    (void)o;
    s_v = v;
    const float t = 1 - v / 1000.0f, in = LV_CLAMP(0.0f, t, 1.0f);
    card_at(lroundf(s_m.from.x + (233 - s_m.from.x) * t), lroundf(s_m.from.y + (GALLERY_CARD_Y + GALLERY_CARD / 2 - s_m.from.y) * t),
            lroundf(s_m.side + (GALLERY_CARD - s_m.side) * t));
    dim(s_leaving && t < 0.05f ? 0 : GALLERY_GIVE_DIM + (DIM - GALLERY_GIVE_DIM) * (int)ceilf(in * 3) / 3);
    lv_obj_set_style_opa(s_btn, (lv_opa_t)LV_CLAMP(0, (int)((in - 0.4f) * 425), 255), 0);
    if (!s_landed && !s_leaving && lv_tick_elaps(s_t0) >= IN_MS) s_landed = lv_tick_get() | 1;   // (its last px take a while)
}
static void rest(void *o)
{
    (void)o;
    if (!s_landed) s_landed = lv_tick_get() | 1;
    s_moving = false;
    lv_obj_invalidate(s_card);
    meter_say("open");
}
static void off(void)             // the one way off the glass
{
    if (!s_all) return;
    void (*gone)(bool) = s_m.gone;
    bool deleted = s_deleted;
    lv_anim_delete(&s_v, NULL);
    gp_spring_stop(&s_z);
    s_moving = false;
    lv_obj_delete(s_all);
    s_all = s_card = s_btn = NULL;
    if (s_m.card) { lv_image_cache_drop(&s_dsc); heap_caps_free(s_m.card); }
    s_m = (gallery_menu_t){ 0 };
    if (gone) gone(deleted);
}
static void off_cb(lv_anim_t *a) { (void)a; meter_say("delete"); off(); }
static void back_done(void *o) { (void)o; meter_say("back"); off(); }
static void run(int to, int ms, lv_anim_exec_xcb_t exec, lv_anim_completed_cb_t done)
{
    lv_anim_t a;
    lv_anim_delete(&s_v, NULL);
    meter();
    lv_anim_init(&a);
    lv_anim_set_var(&a, &s_v);
    lv_anim_set_values(&a, s_v, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, exec);
    lv_anim_set_completed_cb(&a, done);
    lv_anim_start(&a);
}
static void away(void *o, int32_t v)   // v 256..0: it shrinks where it is, and the grid comes back
{
    (void)o;
    s_v = v;
    card_at(233, GALLERY_CARD_Y + GALLERY_CARD / 2, GALLERY_CARD * v / 256);
    if (s_m.dark) { if (v < 128) lv_obj_set_style_bg_opa(s_all, LV_OPA_TRANSP, 0); }
    else dim(DIM * ((v + 85) / 86) / 3);
}
static bool may_delete(void) { return s_all && !s_leaving && s_landed && lv_tick_elaps(s_landed) >= GALLERY_DEL_WAIT; }
static void delete_now(void)
{
    s_leaving = s_deleted = true;
    ui_haptic_tap();
    lv_obj_add_flag(s_btn, LV_OBJ_FLAG_HIDDEN);
    gp_spring_stop(&s_z);
    s_moving = true;
    if (!s_m.card) lv_obj_add_flag(s_card, LV_OBJ_FLAG_HIDDEN), lv_image_set_src(s_card, NULL), s_m.small = NULL;   // (its thumbnail is the grid's again)
    s_m.del();
    s_v = 256;
    if (s_all) run(0, AWAY_MS, away, off_cb);
}
void gallery_menu_back(void)
{
    if (!s_all || s_leaving) return;
    s_leaving = s_moving = true;
    meter();
    const float to = 1000 * (1 - (float)(s_m.rest - s_m.side) / (GALLERY_CARD - s_m.side));
    press_force_back(&s_z, put, back_done, s_v, to);
    gp_spring_leaves(&s_z);              // done as it gets there
}
static bool strayed(void)
{
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    return LV_ABS(p.x - s_p0.x) > 12 || LV_ABS(p.y - s_p0.y) > 12;
}
static void all_cb(lv_event_t *e)      // anywhere but Delete: a tap or a swipe that began here goes back
{
    if (lv_event_get_code(e) == LV_EVENT_RELEASED) gallery_menu_back();
}
static void btn_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) {
        lv_indev_get_point(lv_indev_active(), &s_p0);
        s_mine = may_delete();
        if (s_mine) ui_press_squeeze(s_btn, true);
    } else if (c == LV_EVENT_PRESSING && s_mine && strayed()) {
        s_mine = false;
        ui_press_squeeze(s_btn, false);
    } else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) {
        if (s_mine) ui_press_squeeze(s_btn, false);
        bool go = s_mine && c == LV_EVENT_RELEASED && may_delete();
        s_mine = false;
        if (go) delete_now();
    }
}
static lv_obj_t *bare(lv_obj_t *par)
{
    lv_obj_t *o = lv_obj_create(par);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}
static lv_obj_t *say(lv_obj_t *par, const lv_font_t *f, uint32_t col, const char *t)
{
    lv_obj_t *l = lv_label_create(par);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_label_set_text(l, t);
    return l;
}
static void card_show(void)
{
    if (s_m.card) {
        lv_image_cache_drop(&s_dsc);
        s_dsc = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = GALLERY_CARD, .h = GALLERY_CARD,
                                              .stride = GALLERY_CARD * 2 },
                                  .data_size = GALLERY_CARD * GALLERY_CARD * 2, .data = (const uint8_t *)s_m.card };
        lv_image_set_src(s_card, &s_dsc);
        lv_obj_set_style_bg_opa(s_card, LV_OPA_TRANSP, 0);
    } else {                           // no room for one: its thumbnail as it is, on the card's grey
        lv_image_set_src(s_card, s_m.small);
        lv_obj_set_style_bg_opa(s_card, LV_OPA_COVER, 0);
    }
}
void gallery_menu_open(lv_obj_t *panel, const gallery_menu_t *m)
{
    static bool hooked;
    if (!hooked) { lv_display_add_event_cb(lv_display_get_default(), frame_cb, LV_EVENT_RENDER_READY, NULL); hooked = true; }
    gallery_menu_drop();
    s_m = *m;
    s_leaving = s_deleted = s_mine = false;
    s_landed = 0;
    s_all = bare(panel);
    lv_obj_set_size(s_all, 466, 466);
    lv_obj_add_flag(s_all, LV_OBJ_FLAG_CLICKABLE);   // (a swipe is a way back here: nav.c pd_panel_ok)
    lv_obj_set_style_bg_color(s_all, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_all, m->dark ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(s_all, all_cb, LV_EVENT_RELEASED, NULL);
    s_card = lv_image_create(s_all);
    lv_obj_remove_flag(s_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(s_card, GALLERY_CARD, GALLERY_CARD);
    lv_obj_set_pos(s_card, GALLERY_CARD_X, GALLERY_CARD_Y);
    lv_image_set_inner_align(s_card, LV_IMAGE_ALIGN_CENTER);
    lv_obj_set_style_radius(s_card, GALLERY_CARD_R, 0);
    lv_obj_set_style_bg_color(s_card, lv_color_hex(0x1C1C1E), 0);
    card_show();
    s_btn = bare(s_all);
    lv_obj_set_size(s_btn, 206, 68);
    lv_obj_align(s_btn, LV_ALIGN_TOP_MID, 0, BTN_Y);
    lv_obj_set_style_radius(s_btn, 34, 0);
    lv_obj_set_style_bg_color(s_btn, lv_color_hex(0xFF3B30), 0);
    lv_obj_set_style_bg_opa(s_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_transform_pivot_x(s_btn, LV_PCT(50), 0);
    lv_obj_set_style_transform_pivot_y(s_btn, LV_PCT(50), 0);
    lv_obj_set_flex_flow(s_btn, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_btn, 12, 0);
    lv_obj_add_flag(s_btn, LV_OBJ_FLAG_CLICKABLE | UI_PRESS_OWN_HAPTIC);
    lv_obj_add_event_cb(s_btn, btn_cb, LV_EVENT_ALL, NULL);
    say(s_btn, &lv_font_montserrat_28, 0xFFFFFF, LV_SYMBOL_TRASH);
    say(s_btn, &inter_semibold_26, 0xFFFFFF, "Delete");
    lv_obj_add_event_cb(s_card, card_draw, (lv_event_code_t)(LV_EVENT_DRAW_MAIN | LV_EVENT_PREPROCESS), NULL);
    s_moving = true;
    s_dim = -1;
    meter();
    put(NULL, 1000);
    press_force_spring(&s_z, put, rest, 1000, 0);
}
void gallery_menu_card(uint16_t *card)
{
    if (!s_all || s_leaving) { heap_caps_free(card); return; }
    uint16_t *was = s_m.card;
    s_m.card = card;
    card_show();
    heap_caps_free(was);
}
void gallery_menu_drop(void) { off(); }
bool gallery_menu_up(void) { return s_all != NULL; }
bool gallery_menu_tap_delete(void)
{
    if (!may_delete()) return false;
    delete_now();
    return true;
}

// ---- "Deleted  Undo": the look of Alerts' "Clear other" (watch.c), its line running out along the foot
static lv_obj_t *s_undo, *s_line;
static void (*s_undo_cb)(void), (*s_over_cb)(void);
static bool s_undo_mine;
static void line_w(void *o, int32_t v) { lv_obj_set_width(o, v); }
void gallery_undo_hide(void)
{
    if (!s_undo) return;
    lv_obj_t *o = s_undo;
    lv_anim_delete(s_line, NULL);
    s_undo = s_line = NULL;
    lv_obj_delete_async(o);            // (from its own tap, too)
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}
static void over_cb(lv_anim_t *a) { (void)a; void (*f)(void) = s_over_cb; gallery_undo_hide(); if (f) f(); }
static void undo_now(void)
{
    void (*f)(void) = s_undo_cb;
    ui_haptic_tap();
    gallery_undo_hide();
    if (f) f();
}
static void undo_ev(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    lv_obj_t *o = lv_event_get_current_target(e);
    if (o != s_undo) return;
    if (c == LV_EVENT_PRESSED) {
        lv_indev_get_point(lv_indev_active(), &s_p0);
        s_undo_mine = true;
        ui_press_squeeze(o, true);
    } else if (c == LV_EVENT_PRESSING && s_undo_mine && strayed()) {
        s_undo_mine = false;
        ui_press_squeeze(o, false);
    } else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) {
        bool go = s_undo_mine && c == LV_EVENT_RELEASED;
        if (s_undo_mine) ui_press_squeeze(o, false);
        s_undo_mine = false;
        if (go) undo_now();
    }
}
void gallery_undo_show(lv_obj_t *panel, void (*undo)(void), void (*over)(void))
{
    gallery_undo_hide();
    s_undo_cb = undo;
    s_over_cb = over;
    s_undo_mine = false;
    s_undo = bare(panel);
    lv_obj_set_size(s_undo, LV_SIZE_CONTENT, UNDO_H);
    lv_obj_align(s_undo, LV_ALIGN_TOP_MID, 0, UNDO_Y);
    lv_obj_set_style_radius(s_undo, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_undo, lv_color_hex(0x111114), 0);
    lv_obj_set_style_bg_opa(s_undo, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_undo, 1, 0);
    lv_obj_set_style_border_color(s_undo, lv_color_white(), 0);
    lv_obj_set_style_border_opa(s_undo, 69, 0);
    lv_obj_set_style_pad_hor(s_undo, 28, 0);
    lv_obj_set_style_pad_column(s_undo, 14, 0);
    lv_obj_set_style_transform_pivot_x(s_undo, LV_PCT(50), 0);
    lv_obj_set_style_transform_pivot_y(s_undo, LV_PCT(50), 0);
    lv_obj_set_flex_flow(s_undo, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_undo, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(s_undo, LV_OBJ_FLAG_CLICKABLE | UI_PRESS_OWN_HAPTIC);
    lv_obj_set_ext_click_area(s_undo, 8);
    lv_obj_add_event_cb(s_undo, undo_ev, LV_EVENT_ALL, NULL);
    say(s_undo, &inter_semibold_22, 0x9A9AA2, "Deleted");
    say(s_undo, &inter_semibold_22, 0xFFFFFF, "Undo");
    s_line = bare(s_undo);
    lv_obj_add_flag(s_line, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_size(s_line, LINE_W, 3);
    lv_obj_align(s_line, LV_ALIGN_BOTTOM_LEFT, 0, -6);
    lv_obj_set_style_radius(s_line, 2, 0);
    lv_obj_set_style_bg_color(s_line, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_line, LV_OPA_60, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_line);
    lv_anim_set_exec_cb(&a, line_w);
    lv_anim_set_values(&a, LINE_W, 0);
    lv_anim_set_duration(&a, GALLERY_UNDO_MS);
    lv_anim_set_completed_cb(&a, over_cb);
    lv_anim_start(&a);
}
bool gallery_undo_tap(void)
{
    if (!s_undo) return false;
    undo_now();
    return true;
}
