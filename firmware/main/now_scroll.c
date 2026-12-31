// now_scroll.c: see now_scroll.h
#include "now_scroll.h"
#include "src/core/lv_obj_private.h"
#include "now_logic.h"
#include "esp_heap_caps.h"
#include "misc/cache/instance/lv_image_cache.h"
#include "ui_drag.h"
#include "ui_meas.h"
#include "ui_sheet_pull.h"
#include "ui_shot.h"
#include "use_log.h"

#define PICS      (NOW_CELLS + 1)   // an event and an alert share a row
#define PIC_FLOOR (256 * 1024)      // slow memory left free after each picture; else that card draws itself
#define AHEAD_MS  5
#define STALE_MS  1000              // a finger that rested this long first: what was taken may be old
#define STOP_MS   80                // the glass moved this lately: the touch that stops it is no tap

static struct {
    lv_obj_t *page, *bright, *cell[PICS], *im[PICS];
    ui_shot_t pic[PICS];
    bool tried[PICS];               // its picture was taken, or there was no room
    int n, own, full;
    lv_timer_t *ahead;              // a finger is down, no scroll yet: the pictures, one at a time
    lv_obj_t *under;                // the card it's on: as pressed it isn't the picture's
    uint32_t pressed;
    int took, slow;                 // the pictures' ms: all, and the slowest (one is the frame's gap)
    bool on;                        // from a scroll's first step till it lands
    bool put;                       // moved by us: LVGL says a scroll began and ended
    uint32_t moved;                 // the last step
    int y;
    ui_drag_t g;
    void (*still)(void);
    void (*bright_at)(int y);
    lv_timer_t *watch;
} s;

static void pics_gone(void)
{
    for (int i = 0; i < s.n; i++) {
        if (s.im[i]) {
            lv_obj_remove_flag(s.cell[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_delete(s.im[i]);
        }
        if (s.pic[i].n) lv_image_cache_drop(s.pic[i].band[0]);
        ui_shot_free(&s.pic[i]);
        s.im[i] = s.cell[i] = NULL;
        s.tried[i] = false;
    }
    s.n = 0;
}
static void pic_take(int i)
{
    lv_obj_t *c = s.cell[i];
    s.tried[i] = true;
    if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < (size_t)lv_obj_get_width(c) * NOW_CELL_H * 2 + PIC_FLOOR) return;
    const uint32_t t0 = lv_tick_get();
    if (!ui_shot_take(&s.pic[i], c, 1)) return;     // on black, as the page is, its round corners too: nothing to clip
    const int ms = (int)lv_tick_elaps(t0);
    s.took += ms;
    s.slow = LV_MAX(s.slow, ms);
}
static void pic_show(int i)          // in its card's place
{
    lv_obj_t *c = s.cell[i];
    if (!s.pic[i].n || s.im[i]) return;
    lv_obj_t *o = s.im[i] = lv_image_create(s.page);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flag(o, LV_OBJ_FLAG_FLOATING, c == s.bright);
    lv_image_set_src(o, s.pic[i].band[0]);
    lv_obj_set_pos(o, lv_obj_get_x(c), c == s.bright ? now_bright_y(s.y, s.own, s.full) : lv_obj_get_y(c));
    lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
}
static void pic_next(void)           // one a step: what wasn't there as the scroll began
{
    for (int i = 0; i < s.n; i++) if (!s.tried[i]) { pic_take(i); pic_show(i); return; }
}
static void cells_find(void)
{
    if (s.n) return;
    lv_obj_update_layout(s.page);
    for (uint32_t i = 0; i < lv_obj_get_child_count(s.page) && s.n < PICS; i++) {
        lv_obj_t *c = lv_obj_get_child(s.page, i);
        if (lv_obj_get_height(c) == NOW_CELL_H) s.cell[s.n++] = c;
    }
}
static void ahead_off(void) { if (s.ahead) { lv_timer_delete(s.ahead); s.ahead = NULL; } }
static bool held(bool scrolls);
// The scroll's first frame had a picture to take and four cards to draw: it stood still for 41 to 61 ms (30 Dec 5:08 PM). A finger
// needs about that long to become a scroll, so they are taken meanwhile, and shown only once it does. Let go before: they go
static void ahead_cb(lv_timer_t *t)
{
    (void)t;
    if (!s.on && !held(false)) { ahead_off(); pics_gone(); s.took = s.slow = 0; return; }
    if (s.on) { ahead_off(); return; }
    for (int i = 0; i < s.n; i++) if (!s.tried[i] && s.cell[i] != s.under) { pic_take(i); return; }
}
static void step(void)               // the page is at y: brightness too
{
    s.y = lv_obj_get_scroll_y(s.page);
    s.moved = lv_tick_get();
    const int y = now_bright_y(s.y, s.own, s.full);
    s.bright_at(y);
    for (int i = 0; i < s.n; i++) if (s.im[i] && s.cell[i] == s.bright) lv_obj_set_y(s.im[i], y);
}
static void put(int y) { s.put = true; lv_obj_scroll_to_y(s.page, y, LV_ANIM_OFF); s.put = false; step(); }
static int pics_shown(void) { int n = 0; for (int i = 0; i < s.n; i++) n += s.im[i] != NULL; return n; }
static void landed(void)
{
    if (s.on) ui_meas_end("now scroll");
    if (s.on && s.took) use_log("now scroll: %d of %d cards as pictures in %d ms, the slowest %d", pics_shown(), s.n, s.took, s.slow);
    s.took = s.slow = 0;
    s.on = false;
    if (s.watch) { lv_timer_delete(s.watch); s.watch = NULL; }
    pics_gone();
    // at its end a swipe up is the close's: nothing stretches under it
    lv_obj_set_flag(s.page, LV_OBJ_FLAG_SCROLL_ELASTIC, s.y < s.full);
}
static void spring_step(void *o, int32_t v) { (void)o; if (!s.page) return; put(v); pic_next(); }
static void spring_done(void *o) { (void)o; if (s.page) landed(); }
static void settle(void)             // let go: the end it would come to rest nearer to
{
    if (s.y < 0 || s.y > s.full) return;   // past an end: LVGL brings it back (ui_drag's rubber), and says so
    if (s.y == 0 || s.y == s.full) { landed(); return; }
    const float v = lv_tick_elaps(s.moved) > STOP_MS ? 0 : ui_drag_velocity(&s.g);
    gp_spring(&s.y, spring_step, spring_done, s.y, ui_drag_past_half(s.y, v, s.full) ? s.full : 0, v, UI_SHEET_RESPONSE, UI_SHEET_DAMPING);
}
static bool held(bool scrolls)       // a finger is down (and scrolls it)
{
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in))
        if (lv_indev_get_type(in) == LV_INDEV_TYPE_POINTER && lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED && (!scrolls || lv_indev_get_scroll_obj(in) == s.page)) return true;
    return false;
}
static void lost(lv_timer_t *t)      // a touch taken away (a talk press) never says how it ended
{
    (void)t;
    if (!held(false) && !gp_spring_running(&s.y) && lv_tick_elaps(s.moved) > 4 * STOP_MS) {
        if (s.y < 0 || s.y > s.full) put(LV_CLAMP(0, s.y, s.full));
        settle();
    }
}
static void scroll_cb(lv_event_t *e)
{
    const lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {                 // (a card's too: it bubbles)
        if (s.on) { gp_spring_stop(&s.y); return; }
        lv_obj_t *o = lv_event_get_target_obj(e);
        while (o && o != s.page && lv_obj_get_parent(o) != s.page) o = lv_obj_get_parent(o);
        s.under = o;
        s.pressed = lv_tick_get();
        if (o == s.bright || s.ahead || !lv_obj_has_flag(s.page, LV_OBJ_FLAG_SCROLLABLE)) return;   // (a slide on brightness is no scroll)
        cells_find();
        s.ahead = lv_timer_create(ahead_cb, AHEAD_MS, NULL);
        return;
    }
    if (code == LV_EVENT_RELEASED) {
        if (s.on && !held(true) && !lv_indev_get_scroll_obj(lv_indev_active()) && !gp_spring_running(&s.y)) settle();   // it only stopped it
        return;
    }
    if (lv_event_get_target(e) != s.page) return;
    if (code == LV_EVENT_DELETE) {
        gp_spring_stop(&s.y);
        ahead_off();
        for (int i = 0; i < s.n; i++) s.im[i] = NULL;   // (they go with it)
        pics_gone();
        if (s.watch) lv_timer_delete(s.watch);
        lv_memzero(&s, sizeof(s));
    } else if (s.put) {
        return;
    } else if (code == LV_EVENT_SCROLL_BEGIN) {
        if (lv_event_get_param(e)) return;              // (the way back from past an end)
        gp_spring_stop(&s.y);
        ui_drag_begin(&s.g, s.y);
        if (s.on) return;
        s.on = true;
        if (s.still) s.still();
        ui_meas_begin("now scroll");
        ahead_off();
        if (lv_tick_elaps(s.pressed) > STALE_MS) { pics_gone(); s.took = s.slow = 0; }
        cells_find();
        for (int i = 0; i < s.n; i++) pic_show(i);
        s.watch = lv_timer_create(lost, 100, NULL);
    } else if (code == LV_EVENT_SCROLL) {
        step();
        if (s.y > s.full && !lv_obj_has_flag(s.page, LV_OBJ_FLAG_SCROLL_ELASTIC)) put(s.full);   // (LVGL's step may go past)
        ui_drag_move(&s.g, s.y);
        if (s.on) pic_next();
    } else if (code == LV_EVENT_SCROLL_END) {
        if (s.on && !held(true)) settle();
    }
}
void now_scroll_page(lv_obj_t *page, lv_obj_t *bright, int own, int full, bool at_end, void (*still)(void), void (*bright_at)(int y))
{
    lv_obj_add_flag(page, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(page, LV_OBJ_FLAG_SCROLL_MOMENTUM);   // it goes to one end or the other, on the shared spring
    lv_obj_set_scroll_dir(page, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(page, LV_SCROLLBAR_MODE_OFF);
    lv_obj_t *foot = lv_obj_create(page);           // where the page ends; brightness has a way of its own, outside of it
    lv_obj_remove_style_all(foot);
    lv_obj_remove_flag(foot, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(foot, 1, 1);
    lv_obj_set_pos(foot, 233, 466 + full - 1);
    lv_obj_add_flag(bright, LV_OBJ_FLAG_FLOATING);
    lv_obj_update_layout(page);
    lv_memzero(&s, sizeof(s));
    s.page = page;
    s.bright = bright;
    s.own = own;
    s.full = full;
    s.still = still;
    s.bright_at = bright_at;
    ui_scroll_rubber(page);
    lv_obj_add_event_cb(page, scroll_cb, LV_EVENT_ALL, NULL);
    put(at_end ? full : 0);
    s.moved -= STOP_MS;
    landed();
}
void now_scroll_settle(void)
{
    if (!s.page) return;
    gp_spring_stop(&s.y);
    put(s.y * 2 > s.full ? s.full : 0);
    landed();
}
void now_scroll_hold(bool on) { if (s.page) lv_obj_set_flag(s.page, LV_OBJ_FLAG_SCROLLABLE, !on); }
bool now_scrolls(void) { return s.page != NULL; }
bool now_scroll_moving(void) { return s.page && (s.on || lv_tick_elaps(s.moved) < STOP_MS); }
bool now_scroll_end(void) { return !s.page || (s.y >= s.full && lv_tick_elaps(s.moved) >= STOP_MS); }
int now_scroll_pics(void) { int n = 0; for (int i = 0; i < PICS; i++) n += s.pic[i].n > 0; return n; }
