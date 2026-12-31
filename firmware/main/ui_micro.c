// ui_micro.c: the one-shot micro-animations on screen (see ui_micro.h; timing in micro_anim.c).
// No transforms on groups and no opacity on parents (each would need a layer): sizes, translates
// and each object's own opacity only, so a frame redraws just the small boxes that moved.
#include "ui_micro.h"
#include "micro_anim.h"
#include "haptic.h"
#include "haptic_lab.h"
#include "nav.h"
#include "avatar.h"
#include "ui_press.h"
#include "audio.h"
#include "drag_logic.h"
#include "cam_alert.h"   // cam_quiet_now: no text ticks 9:30 PM to 7 AM
#include "talk_home_logic.h"   // tw_tick_ok: the text tick's rule, host-tested
#include "use_log.h"
#include "nvs.h"
#include "esp_timer.h"
#include <stdio.h>
#include "bsp/esp-bsp.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define ADDED_GREEN 0x30D158   // the system green the status row's bolt uses
#define ADDED_W     8
#define ADDED_H     6

// A prize wheel's ticks (owner, 16 Dec 8:04 PM): the Click buzz and its thump, each gap longer than the
// last, as the wheel slows. The first right away; the speaker has been woken by the touch (audio_click_warm).
#define TICK_GAP_MS   70
#define TICK_SLOW_MS  40   // each gap this much longer
static esp_timer_handle_t s_tick_t;
static int s_ticks_left, s_tick_gap;
static void tick_one(void *arg)
{
    (void)arg;
    if (s_ticks_left <= 0) return;
    haptic_click(HL_CLICK, true);   // Selection, the click everywhere (2:01 PM), with its clack
    if (--s_ticks_left > 0) {
        esp_timer_start_once(s_tick_t, s_tick_gap * 1000);
        s_tick_gap += TICK_SLOW_MS;
    }
}
static int64_t s_tap_at;
static lv_point_t s_down;   // where the finger went down (tap_down_cb)
static bool tap_was_drag(void)
{
    lv_indev_t *in = lv_indev_active();
    if (!in || lv_indev_get_type(in) != LV_INDEV_TYPE_POINTER) return false;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    return !drag_is_tap(p.x - s_down.x, p.y - s_down.y);
}
static bool s_tapped_on_press;   // this touch already clicked when it went down (tap_press_cb)
static bool tap_now(void);
void ui_micro_tap(void)
{
    if (s_tapped_on_press) return;   // clicked on touch-down already: not again on release
    if (tap_was_drag()) return;   // a pull, swipe or volume drag ends in CLICKED too: no Click for it
    tap_now();
}
static bool tap_now(void)   // false: the gate said no
{
    int64_t now = esp_timer_get_time();
    // never over another buzz (a volume drag's Music up ends in a tap too), one per tap
    if (haptic_busy() && now - s_tap_at >= 80000) haptic_skipped();   // counted (not the same tap seen twice)
    if (!haptic_tap_ok(haptic_busy(), now, s_tap_at)) return false;
    s_tap_at = now;
    haptic_click("tap", true);   // the tap buzz (haptic_click)
    return true;
}
// a held control took hold (Music's volume ring): one tap click, never with haptics off or in quiet hours
bool ui_micro_hold_click(void)
{
    if (haptic_strength() == 0 || cam_quiet_now()) return false;
    return tap_now();
}
// THE pop: a push, or a hold, took (press_force.h). One of four, felt and
// picked in Force > Feel, under the same rules as a Click (haptics off, quiet hours), no sound. All within the motor's rating: the
// driver's own ceiling is its 2.26 V peak.
//   DOUBLE  Experimental's row "silent.on" with its saved edits: two taps of one cycle each, 95 ms apart, a little off resonance
//   HARD    12 ms (two cycles) at resonance and full drive, then the brake
//   CLICK   that, and a lighter one as the finger lifts, like a trackpad
//   TICK    a light tick half way to the push, then that
#define EV(kind_, i_, s_, at_, ms_) { (kind_), (i_), (s_), (at_), (ms_), 0, 0, NULL, 0, NULL, 0 }
static const hx_event_t HARD[] = { EV(HX_CONTINUOUS, 100, 50, 0, 12) };
static const hx_event_t LIFT[] = { EV(HX_TRANSIENT, 60, 50, 0, 0) };
static const hx_event_t HALF[] = { EV(HX_TRANSIENT, 40, 90, 0, 0) };
static const hx_event_t HALF_HARD[] = { EV(HX_TRANSIENT, 40, 90, 0, 0), EV(HX_CONTINUOUS, 100, 50, 200, 12) };   // (Feel: the two together)
static int8_t s_pop = -1;
static bool s_pop_new;                // not in flash yet
static bool s_up_due;                 // CLICK's second half
int ui_micro_pop(void)
{
    if (s_pop < 0) {
        nvs_handle_t h;
        uint8_t v = UI_POP_DOUBLE;
        if (nvs_open("press", NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, "pop", &v); nvs_close(h); }
        s_pop = v < UI_POPS ? v : UI_POP_DOUBLE;
    }
    return s_pop;
}
void ui_micro_pop_set(int pop)
{
    if (pop < 0 || pop >= UI_POPS || pop == ui_micro_pop()) return;
    s_pop = (int8_t)pop;
    s_pop_new = true;
}
void ui_micro_pop_keep(void)          // as Feel closes: a write to flash stops everything a moment, a buzz too
{
    if (!s_pop_new) return;
    s_pop_new = false;
    nvs_handle_t h;
    esp_err_t e = nvs_open("press", NVS_READWRITE, &h);
    if (e == ESP_OK) { e = nvs_set_u8(h, "pop", (uint8_t)s_pop); if (e == ESP_OK) e = nvs_commit(h); nvs_close(h); }
    use_log("press: the pop is now %d%s", s_pop, e == ESP_OK ? "" : ", not kept");
}
bool ui_micro_pop_quiet(void) { return haptic_strength() == 0 || cam_quiet_now(); }
static bool pop_play(const char *name, const hx_event_t *ev, int n)
{
    if (ui_micro_pop_quiet()) return false;
    hx_pattern_t p = { name, HX_SOUND_NONE, (uint8_t)n, ev };
    if (haptic_busy()) haptic_stop();
    s_tap_at = esp_timer_get_time();
    return haptic_play_events(&p);
}
// DOUBLE's row, read a moment before, so it comes with the zoom's first frame
static hx_event_t s_card_ev[HX_EV_MAX];
static int s_card_n;
void ui_micro_hold_card_ready(void)
{
    s_card_n = 0;
    if (ui_micro_pop() != UI_POP_DOUBLE) return;
    int i = hx_named_index("silent.on");
    const hx_pattern_t *d = hx_named(i);
    if (!d) return;
    hx_edit_t ed[HX_EV_MAX];
    haptic_hx_edits(i, ed);
    s_card_n = hx_apply(d, ed, s_card_ev);
}
bool ui_micro_hold_card(void)
{
    s_up_due = false;
    if (ui_micro_pop() != UI_POP_DOUBLE) {
        bool ok = pop_play("pop", HARD, 1);
        s_up_due = ok && s_pop == UI_POP_CLICK;
        return ok;
    }
    if (!s_card_n) ui_micro_hold_card_ready();
    int n = s_card_n;
    s_card_n = 0;   // (the next one reads the row again)
    return n ? pop_play("silent.on", s_card_ev, n) : pop_play("pop", HARD, 1);
}
void ui_micro_pop_lift(void) { if (s_up_due) { s_up_due = false; pop_play("pop.up", LIFT, 1); } }
void ui_micro_pop_half(void) { if (ui_micro_pop() == UI_POP_TICK) pop_play("pop.half", HALF, 1); }
void ui_micro_pop_try(int pop)        // Feel: this one, now (CLICK's second half as the finger lifts)
{
    ui_micro_pop_set(pop);
    if (pop == UI_POP_TICK) pop_play("pop", HALF_HARD, 2);
    else ui_micro_hold_card();
}
// a held control opened its own mode (Music's volume ring): a firm buzz the finger can feel, every time. It's the
// person's own act, so quiet hours and Silent don't stop it (Silent mutes sounds; this has none), nor the tap gate:
// only haptics off (strength 0). Heavy (Experimental's named one, with any edits), vibration only.
bool ui_micro_hold_buzz(void)
{
    if (haptic_strength() == 0) return false;
    int i = hx_named_index("heavy");
    const hx_pattern_t *d = hx_named(i);
    if (!d) return false;
    hx_edit_t ed[HX_EV_MAX];
    hx_event_t ev[HX_EV_MAX];
    haptic_hx_edits(i, ed);
    hx_pattern_t p = { "hold", HX_SOUND_NONE, (uint8_t)hx_apply(d, ed, ev), ev };
    if (haptic_busy()) haptic_stop();   // never queued behind a tick: felt as the mode opens
    s_tap_at = esp_timer_get_time();    // the tap gate counts it as this touch's buzz
    return haptic_play_events(&p);
}
bool ui_micro_tap_quiet(void) { return haptic_quiet_after_tap(esp_timer_get_time(), s_tap_at); }
// Every control made with ui_press clicks when it's tapped (owner, 16 Dec 8:07/8:09 PM; back 9:03 PM)
void ui_haptic_tap(void) { ui_micro_tap(); }

// Every tap on anything that acts clicks, not only ui_press controls (owner, 16 Dec 10:21 PM: the app
// switcher, settings rows, approving, to-dos): the touch input reports each real tap (never a scroll or
// drag) with the object it landed on. A whole-screen panel (home, a panel's background) only soaks up
// touches, so it stays quiet, as does anything without an event handler or with its own buzz.
static void tap_any_cb(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_param(e);
    if (!o || lv_obj_get_width(o) >= 440 || lv_obj_get_event_count(o) == 0) return;
    if (lv_obj_has_flag(o, UI_PRESS_OWN_HAPTIC)) return;
    ui_micro_tap();
}
static void tap_down_cb(lv_event_t *e) { lv_indev_get_point(lv_event_get_current_target(e), &s_down); }   // the indev itself
// Real time (coordinator for the owner, 17 Dec 2:05 PM): a button or row that isn't in anything that
// scrolls clicks when the finger goes DOWN. In a list that scrolls it still clicks on release, so the
// start of a scroll never ticks.
static bool in_scroller(lv_obj_t *o)
{
    for (lv_obj_t *p = o; p; p = lv_obj_get_parent(p))
        if (lv_obj_has_flag(p, LV_OBJ_FLAG_SCROLLABLE) &&
            (lv_obj_get_scroll_top(p) > 0 || lv_obj_get_scroll_bottom(p) > 0 ||
             lv_obj_get_scroll_left(p) > 0 || lv_obj_get_scroll_right(p) > 0)) return true;
    return false;
}
static void tap_press_cb(lv_event_t *e)
{
    (void)e;
    s_tapped_on_press = false;
    lv_obj_t *o = lv_indev_get_active_obj();
    if (!o || lv_obj_get_width(o) >= 440 || lv_obj_get_event_count(o) == 0) return;
    if (!lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE) || lv_obj_has_flag(o, UI_PRESS_OWN_HAPTIC)) return;
    if (in_scroller(o)) return;
    s_tapped_on_press = tap_now();   // a text tick or another buzz in the way: the release tries again
}
void ui_micro_tap_everywhere(void)
{
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in))
        if (lv_indev_get_type(in) == LV_INDEV_TYPE_POINTER) {
            lv_indev_add_event_cb(in, tap_down_cb, LV_EVENT_PRESSED, NULL);   // first: ui_micro_tap measures from it
            lv_indev_add_event_cb(in, tap_press_cb, LV_EVENT_PRESSED, NULL);
            lv_indev_add_event_cb(in, tap_any_cb, LV_EVENT_CLICKED, NULL);
        }
}

// ---- Text (owner, 17 Dec 5:51 PM; 18 Dec 9:53 AM: the Thinking pulses are gone, too many vibrations
// with text rendering at the same time, and the text tick is the plain Selection click)
// A light tap as each block of text appears (a reply bubble, a new sentence): at most one every
// TEXT_GAP_MS, never while a finger is on the glass (scrolling: the owner disliked scroll buzzes).
#define TEXT_GAP_MS 150
static unsigned s_text_ticks, s_text_skipped;
bool ui_micro_text_tick(bool chat_text)
{
    static int64_t at;
    if (chat_text != nav_chat_open()) return false;   // only the screen you're looking at (18 Dec: one click, not two)
    int64_t now = esp_timer_get_time();
    bool finger = false;
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in))
        finger |= lv_indev_get_type(in) == LV_INDEV_TYPE_POINTER && lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED;
    // the gap (let go, never queued), a finger, haptics off, another buzz, night: still (tw_tick_ok, host-tested)
    if (!tw_tick_ok(now, at, TEXT_GAP_MS, cam_quiet_now(), haptic_strength() == 0, finger, haptic_busy() || ui_micro_tap_quiet())) {
        s_text_skipped++;
        return false;
    }
    at = now;
    s_text_ticks++;
    haptic_click("text", false);   // exactly Selection, the click everywhere: "click, click" with the text
    return true;
}
int ui_text_words(const char *t)
{
    int n = 0;
    for (const char *c = t; c && *c; c++) if (*c != ' ' && *c != '\n' && (c[1] == ' ' || c[1] == '\n' || c[1] == 0)) n++;
    return n;
}
bool ui_micro_text_shown(const char *text, int *seen, bool chat_text)
{
    int n = ui_text_words(text);
    bool t = n > *seen && ui_micro_text_tick(chat_text);
    *seen = n;
    return t;
}
void ui_micro_text_stats(unsigned *ticks, unsigned *skipped)
{
    *ticks = s_text_ticks; *skipped = s_text_skipped;
    s_text_ticks = s_text_skipped = 0;
}

void ui_micro_ticks(int n)
{
    if (!s_tick_t) {
        const esp_timer_create_args_t a = { .callback = tick_one, .name = "ticks" };
        if (esp_timer_create(&a, &s_tick_t) != ESP_OK) return;
    }
    esp_timer_stop(s_tick_t);
    s_ticks_left = n;
    s_tick_gap = TICK_GAP_MS;
    tick_one(NULL);
}

void ui_micro_buzz(const char *preset, bool only_silent)
{
    if (only_silent && !audio_incognito()) return;
    if (!strcmp(preset, HL_CLICK)) { haptic_click("micro", false); return; }   // Selection, no clack (as before)
    int i = hl_preset_find(preset);
    if (i < 0) return;
    hl_seq_t q;
    haptic_lab_seq(i, &q);
    haptic_play_seq(&q, "micro");   // not the preset's name: Click's speaker tick is for the Haptics app only
}

// ------------------------------------------------------------------ #2 Added!
static lv_obj_t *s_added;            // the whole effect: a clear, unclickable box on the top layer
static lv_obj_t *s_added_circle;
static lv_obj_t *s_confetti[MA_CONFETTI_N];
static int s_added_x, s_added_y, s_added_t;

// Strokes drawn one after another as p goes 0..1 (by length), in parts of the box (x0, y0, d x d)
typedef struct { float x0, y0, x1, y1; } seg_t;
static void draw_strokes(lv_layer_t *layer, const seg_t *sg, int n, float p, float x0, float y0, float d,
                         int32_t width, lv_color_t col, lv_opa_t opa)
{
    if (p <= 0) return;
    float total = 0;
    for (int i = 0; i < n; i++) total += hypotf(sg[i].x1 - sg[i].x0, sg[i].y1 - sg[i].y0);
    float want = p * total;
    lv_draw_line_dsc_t ld;
    lv_draw_line_dsc_init(&ld);
    ld.color = col;
    ld.width = width;
    ld.round_start = ld.round_end = 1;
    ld.opa = opa;
    for (int i = 0; i < n && want > 0; i++) {
        float len = hypotf(sg[i].x1 - sg[i].x0, sg[i].y1 - sg[i].y0), k = want >= len ? 1 : want / len;
        ld.p1.x = (lv_value_precise_t)(x0 + d * sg[i].x0);
        ld.p1.y = (lv_value_precise_t)(y0 + d * sg[i].y0);
        ld.p2.x = (lv_value_precise_t)(x0 + d * (sg[i].x0 + k * (sg[i].x1 - sg[i].x0)));
        ld.p2.y = (lv_value_precise_t)(y0 + d * (sg[i].y0 + k * (sg[i].y1 - sg[i].y0)));
        lv_draw_line(layer, &ld);
        want -= len;
    }
}
// the tick: down-right, then the long stroke up-right (the Added! circle's, reused by the answers)
static const seg_t TICK[2] = { { 0.28f, 0.52f, 0.44f, 0.68f }, { 0.44f, 0.68f, 0.73f, 0.36f } };
static const seg_t CROSS[2] = { { 0.32f, 0.32f, 0.68f, 0.68f }, { 0.68f, 0.32f, 0.32f, 0.68f } };

static void added_tick_draw(lv_event_t *e)
{
    lv_obj_t *c = lv_event_get_current_target(e);
    lv_area_t a;
    lv_obj_get_coords(c, &a);
    float d = lv_area_get_width(&a);
    int32_t w = (int32_t)(d * 0.09f) < 3 ? 3 : (int32_t)(d * 0.09f);
    draw_strokes(lv_event_get_layer(e), TICK, 2, ma_tick(s_added_t), a.x1, a.y1, d, w, lv_color_white(),
                 (lv_opa_t)(255 * ma_added_opa(s_added_t)));
}

static void added_exec(void *var, int32_t t)
{
    (void)var;
    s_added_t = t;
    int d = (int)lroundf(MA_ADDED_D * ma_added_scale(t));
    if (d < 1) d = 1;
    if (lv_obj_get_width(s_added_circle) != d) {
        lv_obj_set_size(s_added_circle, d, d);
        lv_obj_set_pos(s_added_circle, s_added_x - d / 2, s_added_y - d / 2);
    }
    lv_opa_t opa = (lv_opa_t)(255 * ma_added_opa(t));
    if (lv_obj_get_style_bg_opa(s_added_circle, 0) != opa) lv_obj_set_style_bg_opa(s_added_circle, opa, 0);
    if (t >= MA_TICK_T0 && t <= MA_TICK_T0 + MA_TICK_MS + 40) lv_obj_invalidate(s_added_circle);   // the tick drawing in
    for (int i = 0; i < MA_CONFETTI_N; i++) {
        float dx, dy, o;
        ma_confetti(i, t, &dx, &dy, &o);
        lv_obj_t *c = s_confetti[i];
        if (o <= 0) {
            if (!lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN)) lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(c, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_pos(c, s_added_x + (int)lroundf(dx) - ADDED_W / 2, s_added_y + (int)lroundf(dy) - ADDED_H / 2);
        lv_obj_set_style_bg_opa(c, (lv_opa_t)(255 * o), 0);
    }
}

static void added_done(lv_anim_t *a)
{
    (void)a;
    if (s_added) lv_obj_delete(s_added);   // the delete event clears the pointers
}

static void added_deleted(lv_event_t *e)
{
    (void)e;
    s_added = NULL;
    s_added_circle = NULL;
}

static lv_obj_t *plain(lv_obj_t *parent, int w, int h, int radius, uint32_t rgb)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(rgb), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}

void ui_micro_added(int x, int y)
{
    static const uint32_t colours[MA_CONFETTI_N] = { 0xFF453A, 0xFFD60A, 0x0A84FF, 0x30D158, 0xBF5AF2, 0xFF9F0A, 0x64D2FF, 0xFF375F };
    if (bsp_display_lock(2000) != ESP_OK) return;   // called from the main loop: never an endless wait
    if (s_added) lv_obj_delete(s_added);   // a second one starts over
    s_added_x = x;
    s_added_y = y;
    s_added = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_added);
    lv_obj_remove_flag(s_added, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_added, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_added, 466, 466);
    lv_obj_add_event_cb(s_added, added_deleted, LV_EVENT_DELETE, NULL);
    for (int i = 0; i < MA_CONFETTI_N; i++) {   // behind the circle: they burst from its edge
        s_confetti[i] = plain(s_added, ADDED_W, ADDED_H, 2, colours[i]);
        lv_obj_add_flag(s_confetti[i], LV_OBJ_FLAG_HIDDEN);
    }
    s_added_circle = plain(s_added, 1, 1, LV_RADIUS_CIRCLE, ADDED_GREEN);
    lv_obj_add_event_cb(s_added_circle, added_tick_draw, LV_EVENT_DRAW_MAIN_END, NULL);
    s_added_t = 0;
    added_exec(NULL, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_added);
    lv_anim_set_exec_cb(&a, added_exec);
    lv_anim_set_values(&a, 0, MA_ADDED_TOTAL_MS);
    lv_anim_set_duration(&a, MA_ADDED_TOTAL_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_linear);
    lv_anim_set_completed_cb(&a, added_done);
    lv_anim_start(&a);
    bsp_display_unlock();
    ui_micro_buzz("Success", true);
}

// ------------------------------------------------------------------ #3 Nope shake
static void shake_exec(void *o, int32_t t) { lv_obj_set_style_translate_x(o, (int32_t)lroundf(ma_shake_x(t)), 0); }
static void shake_done(lv_anim_t *a) { lv_obj_remove_local_style_prop(a->var, LV_STYLE_TRANSLATE_X, 0); }

void ui_micro_shake(lv_obj_t *o, bool haptic)
{
    if (haptic) ui_micro_buzz("Error", true);
    if (!o) return;
    lv_anim_delete(o, shake_exec);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, shake_exec);
    lv_anim_set_values(&a, 0, MA_SHAKE_MS);
    lv_anim_set_duration(&a, MA_SHAKE_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_linear);
    lv_anim_set_completed_cb(&a, shake_done);
    lv_anim_start(&a);
}

// ------------------------------------------------------------------ #4 Bolt pop
static void bolt_exec(void *o, int32_t t)
{
    float s = ma_bolt_scale(t);
    if (s < 0.02f) s = 0.02f;
    lv_obj_set_style_transform_scale(o, (int32_t)lroundf(256 * s), 0);
}
static void bolt_done(lv_anim_t *a)
{
    // no transform at rest: back to a plain label (a scale of 256 would still need a layer)
    lv_obj_remove_local_style_prop(a->var, LV_STYLE_TRANSFORM_SCALE_X, 0);
    lv_obj_remove_local_style_prop(a->var, LV_STYLE_TRANSFORM_SCALE_Y, 0);
}

typedef struct { int cx, cy, h; } ring_t;
static void ring_exec(void *o, int32_t t)
{
    ring_t *r = lv_obj_get_user_data(o);
    float opa;
    int d = (int)lroundf(r->h * ma_ring(t, &opa));
    lv_obj_set_size(o, d, d);
    lv_obj_set_pos(o, r->cx - d / 2, r->cy - d / 2);
    lv_obj_set_style_border_opa(o, (lv_opa_t)(255 * opa), 0);
}
static void ring_done(lv_anim_t *a)
{
    lv_obj_t *o = a->var;
    free(lv_obj_get_user_data(o));
    lv_obj_delete(o);
}

void ui_micro_bolt_pop(lv_obj_t *bolt, uint32_t rgb)
{
    if (!bolt || lv_obj_has_flag(bolt, LV_OBJ_FLAG_HIDDEN)) return;
    lv_obj_t *parent = lv_obj_get_parent(bolt);
    if (parent) lv_obj_add_flag(parent, LV_OBJ_FLAG_OVERFLOW_VISIBLE);   // the 1.3x overshoot isn't cut off
    lv_obj_set_style_transform_pivot_x(bolt, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(bolt, lv_pct(50), 0);
    lv_anim_delete(bolt, bolt_exec);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, bolt);
    lv_anim_set_exec_cb(&a, bolt_exec);
    lv_anim_set_values(&a, 0, MA_BOLT_MS);
    lv_anim_set_duration(&a, MA_BOLT_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_linear);
    lv_anim_set_completed_cb(&a, bolt_done);
    bolt_exec(bolt, 0);
    lv_anim_start(&a);

    // the ring, only where it would be seen (the drawer's bolt pops unseen while home shows)
    if (lv_obj_get_screen(bolt) != lv_screen_active() || !lv_obj_is_visible(bolt)) return;
    ring_t *r = malloc(sizeof(*r));
    if (!r) return;
    lv_obj_update_layout(bolt);
    lv_area_t c;
    lv_obj_get_coords(bolt, &c);
    r->cx = (c.x1 + c.x2) / 2;
    r->cy = (c.y1 + c.y2) / 2;
    r->h = lv_area_get_height(&c);
    lv_obj_t *o = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(o, 2, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(rgb), 0);
    lv_obj_set_user_data(o, r);
    ring_exec(o, 0);
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, ring_exec);
    lv_anim_set_values(&a, 0, MA_RING_MS);
    lv_anim_set_duration(&a, MA_RING_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_linear);
    lv_anim_set_completed_cb(&a, ring_done);
    lv_anim_start(&a);
}

// ------------------------------------------------------------------ #5 Squishy toggle
typedef struct { int t; bool on; } squish_t;   // t < 0: at rest

static void squish_exec(void *sw, int32_t t)
{
    squish_t *s = lv_obj_get_user_data(sw);
    s->t = t;
    lv_obj_invalidate(sw);
}
static void squish_done(lv_anim_t *a)
{
    squish_t *s = lv_obj_get_user_data(a->var);
    s->t = -1;
    lv_obj_invalidate(a->var);
}

static void squish_event(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_current_target(e);
    squish_t *s = lv_obj_get_user_data(sw);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_DELETE) {
        free(s);
        lv_obj_set_user_data(sw, NULL);
        return;
    }
    if (!s) return;
    if (code == LV_EVENT_REFR_EXT_DRAW_SIZE) {   // room for the overshoot past the track's end
        lv_event_set_ext_draw_size(e, (int32_t)MA_SQUISH_OVER_PX + 3);
        return;
    }
    if (code == LV_EVENT_VALUE_CHANGED) {
        s->on = lv_obj_has_state(sw, LV_STATE_CHECKED);
        lv_anim_delete(sw, squish_exec);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, sw);
        lv_anim_set_exec_cb(&a, squish_exec);
        lv_anim_set_values(&a, 0, MA_SQUISH_MS);
        lv_anim_set_duration(&a, MA_SQUISH_MS);
        lv_anim_set_path_cb(&a, lv_anim_path_linear);
        lv_anim_set_completed_cb(&a, squish_done);
        squish_exec(sw, 0);
        lv_anim_start(&a);
        tap_now();   // the standard tap (Silent on with Click buzz, 20 Dec), through the tap gate: one per touch
        return;
    }
    if (code != LV_EVENT_DRAW_MAIN_END) return;
    // the knob, as lv_switch places it (a circle the track's height, its paddings applied), at
    // our own position along the travel, stretched about its centre
    lv_area_t c;
    lv_obj_get_coords(sw, &c);
    int32_t h = lv_area_get_height(&c), travel = lv_area_get_width(&c) - h;
    float pos;
    if (s->t < 0) pos = lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0;
    else {
        float p = ma_squish_pos(s->t, (float)travel);
        pos = s->on ? p : 1 - p;
    }
    int32_t pl = lv_obj_get_style_pad_left(sw, LV_PART_KNOB), pr = lv_obj_get_style_pad_right(sw, LV_PART_KNOB);
    int32_t pt = lv_obj_get_style_pad_top(sw, LV_PART_KNOB), pb = lv_obj_get_style_pad_bottom(sw, LV_PART_KNOB);
    // lv_switch: x1 = left + travel * pos, the knob [x1 - pl, x1 + h - 1 + pr] (pad -3: 26 px in 32)
    float kw = (float)(h + pl + pr), cx = c.x1 + travel * pos + (h + pr - pl) / 2.0f;
    float w = kw * (s->t < 0 ? 1 : ma_squish_w(s->t));
    lv_area_t k = {
        .x1 = (int32_t)lroundf(cx - w / 2), .x2 = (int32_t)lroundf(cx + w / 2) - 1,
        .y1 = c.y1 - pt, .y2 = c.y2 + pb,
    };
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_color = lv_obj_get_style_bg_color(sw, LV_PART_KNOB);
    d.bg_opa = LV_OPA_COVER;
    lv_draw_rect(lv_event_get_layer(e), &d, &k);
}

void ui_micro_squish_switch(lv_obj_t *sw)
{
    squish_t *s = calloc(1, sizeof(*s));
    if (!s) return;   // no memory: the switch keeps LVGL's own knob
    s->t = -1;
    lv_obj_set_user_data(sw, s);
    lv_obj_set_style_anim_duration(sw, 0, 0);                    // LVGL's knob jumps (and is clear)
    lv_obj_set_style_bg_opa(sw, LV_OPA_TRANSP, LV_PART_KNOB);    // its colour still comes from the style
    lv_obj_set_style_bg_opa(sw, LV_OPA_TRANSP, LV_PART_KNOB | LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, squish_event, LV_EVENT_ALL, NULL);
    lv_obj_refresh_ext_draw_size(sw);
}

// ------------------------------------------------------------------ answer buttons (1, 2, E, G)
// One state per red / green answer pill, made with it (ui_micro_answer_attach), freed with it.
enum { ICON_NONE, ICON_ENVELOPE, ICON_CLOCK };
typedef struct {
    int t;            // < 0: not played yet; else ms into the tap's animation (held at the end)
    bool yes;
    uint8_t icon;
    lv_obj_t *icon_obj, *word;
} answer_t;

#define ICON_SZ 22

static void envelope_draw(lv_layer_t *layer, const lv_area_t *a, const answer_t *s)
{
    // a 22 x 15 envelope (white outline), its flap: open = a peak above the top edge, shut = a V down
    float x0 = a->x1, w = ICON_SZ, top = a->y1 + 4, h = 15, f = s->t < 0 ? 0 : ma_flap(s->t);
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_opa = LV_OPA_TRANSP;
    r.border_color = lv_color_white();
    r.border_width = 2;
    r.radius = 2;
    lv_area_t box = { (int32_t)x0, (int32_t)top, (int32_t)(x0 + w - 1), (int32_t)(top + h - 1) };
    lv_draw_rect(layer, &r, &box);
    float apex = top - 4 + f * (4 + h * 0.6f);   // from 4 px above the top to 60% down
    lv_draw_line_dsc_t ld;
    lv_draw_line_dsc_init(&ld);
    ld.color = lv_color_white();
    ld.width = 2;
    ld.round_start = ld.round_end = 1;
    ld.p1.x = (lv_value_precise_t)(x0 + 1); ld.p1.y = (lv_value_precise_t)(top + 1);
    ld.p2.x = (lv_value_precise_t)(x0 + w / 2); ld.p2.y = (lv_value_precise_t)apex;
    lv_draw_line(layer, &ld);
    ld.p1.x = (lv_value_precise_t)(x0 + w - 2);
    lv_draw_line(layer, &ld);
    float k = s->t < 0 ? 0 : ma_seal(s->t);   // the seal: a white disc with a green tick, bottom right
    if (k > 0) {
        float d = 10 * k, cx = x0 + w - 2, cy = top + h - 1;
        lv_draw_rect_dsc_t c;
        lv_draw_rect_dsc_init(&c);
        c.bg_color = lv_color_white();
        c.radius = LV_RADIUS_CIRCLE;
        lv_area_t ca = { (int32_t)(cx - d / 2), (int32_t)(cy - d / 2), (int32_t)(cx + d / 2), (int32_t)(cy + d / 2) };
        lv_draw_rect(layer, &c, &ca);
        if (k >= 0.9f) draw_strokes(layer, TICK, 2, 1, cx - 5, cy - 5, 10, 2, lv_color_hex(ADDED_GREEN), LV_OPA_COVER);
    }
}

static void clock_draw(lv_layer_t *layer, const lv_area_t *a)
{
    // a 16 px clock face (white ring) with its hands, two bells on top and two little feet
    float cx = a->x1 + ICON_SZ / 2.0f, cy = a->y1 + 12;
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_opa = LV_OPA_TRANSP;
    r.border_color = lv_color_white();
    r.border_width = 2;
    r.radius = LV_RADIUS_CIRCLE;
    lv_area_t face = { (int32_t)(cx - 8), (int32_t)(cy - 8), (int32_t)(cx + 7), (int32_t)(cy + 7) };
    lv_draw_rect(layer, &r, &face);
    static const seg_t BITS[] = {
        { 0.50f, 0.55f, 0.50f, 0.36f },   // hands (in a 22 px box)
        { 0.50f, 0.55f, 0.63f, 0.62f },
        { 0.14f, 0.22f, 0.30f, 0.08f },   // bells
        { 0.70f, 0.08f, 0.86f, 0.22f },
        { 0.27f, 0.88f, 0.20f, 0.97f },   // feet
        { 0.73f, 0.88f, 0.80f, 0.97f },
    };
    for (int i = 0; i < 6; i++) draw_strokes(layer, &BITS[i], 1, 1, a->x1, a->y1 - 1, ICON_SZ, 2, lv_color_white(), LV_OPA_COVER);
}

static void icon_draw(lv_event_t *e)
{
    answer_t *s = lv_event_get_user_data(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_current_target(e), &a);
    if (s->icon == ICON_ENVELOPE) envelope_draw(lv_event_get_layer(e), &a, s);
    else clock_draw(lv_event_get_layer(e), &a);
}

// the button's own extras: the generic tick / X in its middle, or the clock's "z"
static void answer_draw(lv_event_t *e)
{
    answer_t *s = lv_event_get_user_data(e);
    if (s->t < 0) return;
    lv_obj_t *b = lv_event_get_current_target(e);
    lv_area_t a;
    lv_obj_get_coords(b, &a);
    int32_t h = lv_area_get_height(&a);
    if (s->icon == ICON_NONE) {   // a square half the button's height, in its middle
        float d = h * 0.5f, x0 = (a.x1 + a.x2) / 2.0f - d / 2, y0 = (a.y1 + a.y2) / 2.0f - d / 2;
        int32_t w = h / 12 < 3 ? 3 : h / 12;
        draw_strokes(lv_event_get_layer(e), s->yes ? TICK : CROSS, 2, ma_mark(s->t), x0, y0, d, w, lv_color_white(), LV_OPA_COVER);
    } else if (s->icon == ICON_CLOCK && s->icon_obj) {
        float rise, opa;
        ma_z(s->t, &rise, &opa);
        if (opa <= 0) return;
        lv_area_t ic;
        lv_obj_get_coords(s->icon_obj, &ic);
        lv_draw_label_dsc_t ld;
        lv_draw_label_dsc_init(&ld);
        ld.color = lv_color_white();
        ld.opa = (lv_opa_t)(255 * opa);
        ld.font = &lv_font_montserrat_14;
        ld.text = "z";
        int32_t zx = ic.x2 - 2, zy = ic.y1 - 2 - (int32_t)rise;
        if (zy < a.y1 + 2) zy = a.y1 + 2;   // inside the button
        lv_area_t za = { zx, zy, zx + 12, zy + 16 };
        lv_draw_label(lv_event_get_layer(e), &ld, &za);
    }
}

static void answer_free(lv_event_t *e) { free(lv_event_get_user_data(e)); }

void ui_micro_answer_attach(lv_obj_t *btn, bool yes, lv_obj_t *word, const char *text)
{
    answer_t *s = calloc(1, sizeof(*s));
    if (!s) return;
    s->t = -1;
    s->yes = yes;
    s->word = word;
    s->icon = !text ? ICON_NONE : !strcmp(text, "Draft reply") ? ICON_ENVELOPE : !strcmp(text, "Snooze") ? ICON_CLOCK : ICON_NONE;
    lv_obj_set_user_data(btn, s);
    lv_obj_add_event_cb(btn, answer_draw, LV_EVENT_DRAW_MAIN_END, s);
    lv_obj_add_event_cb(btn, answer_free, LV_EVENT_DELETE, s);
    if (s->icon != ICON_NONE) {   // the icon left of the word: the pill lays the two out in a row
        s->icon_obj = lv_obj_create(btn);
        lv_obj_remove_style_all(s->icon_obj);
        lv_obj_remove_flag(s->icon_obj, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(s->icon_obj, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(s->icon_obj, ICON_SZ, ICON_SZ + 2);
        lv_obj_set_style_transform_pivot_x(s->icon_obj, ICON_SZ / 2, 0);
        lv_obj_set_style_transform_pivot_y(s->icon_obj, ICON_SZ / 2, 0);
        lv_obj_add_event_cb(s->icon_obj, icon_draw, LV_EVENT_DRAW_MAIN_END, s);
        lv_obj_move_to_index(s->icon_obj, 0);
        lv_obj_set_flex_flow(btn, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(btn, 8, 0);
    }
}

static int answer_ms(const answer_t *s)
{
    if (s->icon == ICON_ENVELOPE) return MA_ENVELOPE_MS > MA_YES_MS ? MA_ENVELOPE_MS : MA_YES_MS;
    if (s->icon == ICON_CLOCK) return MA_CLOCK_MS;
    return s->yes ? MA_YES_MS : MA_NO_MS;
}

static void answer_exec(void *o, int32_t t)
{
    answer_t *s = lv_obj_get_user_data(o);
    if (!s) return;
    s->t = t;
    // Snooze rattles its clock instead of the shake-off: its squish comes back like a yes's
    lv_obj_set_style_transform_scale(o, (int32_t)lroundf(256 * ma_press_scale(t, s->yes || s->icon == ICON_CLOCK)), 0);
    if (s->icon == ICON_NONE) {
        if (s->word) lv_obj_set_style_text_opa(s->word, (lv_opa_t)(255 * ma_press_word(t)), 0);
        if (!s->yes) lv_obj_set_style_translate_x(o, (int32_t)lroundf(ma_no_x(t)), 0);
    } else if (s->icon == ICON_CLOCK) {
        lv_obj_set_style_transform_rotation(s->icon_obj, (int32_t)lroundf(10 * ma_rattle_deg(t)), 0);
        lv_obj_set_style_translate_y(s->icon_obj, (int32_t)lroundf(ma_hop(t)), 0);
    }
    lv_obj_invalidate(o);   // the mark, the flap, the z: all inside the button
}

static void answer_done(lv_anim_t *a)
{
    lv_obj_t *o = a->var;
    answer_t *s = lv_obj_get_user_data(o);
    // at rest: no transforms left (each would keep a layer); the tick / X / sealed envelope stays drawn
    lv_obj_remove_local_style_prop(o, LV_STYLE_TRANSFORM_SCALE_X, 0);
    lv_obj_remove_local_style_prop(o, LV_STYLE_TRANSFORM_SCALE_Y, 0);
    lv_obj_remove_local_style_prop(o, LV_STYLE_TRANSLATE_X, 0);
    if (s && s->icon_obj) {
        lv_obj_remove_local_style_prop(s->icon_obj, LV_STYLE_TRANSFORM_ROTATION, 0);
        lv_obj_remove_local_style_prop(s->icon_obj, LV_STYLE_TRANSLATE_Y, 0);
    }
}

void ui_micro_answer_play(lv_obj_t *btn)
{
    answer_t *s = btn ? lv_obj_get_user_data(btn) : NULL;
    ui_micro_tap();   // Click, as for any tap
    if (!s || s->t >= 0) return;   // not an answer pill, or already played
    lv_obj_set_style_transform_pivot_x(btn, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(btn, lv_pct(50), 0);
    int ms = answer_ms(s);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, btn);
    lv_anim_set_exec_cb(&a, answer_exec);
    lv_anim_set_values(&a, 0, ms);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, lv_anim_path_linear);
    lv_anim_set_completed_cb(&a, answer_done);
    answer_exec(btn, 0);
    lv_anim_start(&a);
}

// ------------------------------------------------------------------ 9 To-do done
typedef struct {
    int t;
    lv_obj_t *label, *box;
    lv_color_t ink;          // the text's colour before it greys
    uint8_t n;               // lines of text
    int16_t lx0[8], lx1[8], ly[8];   // each line's ends and middle, relative to the label
} todo_t;
#define TODO_GREY 0x8E8E93
#define TODO_BOX  24

static void todo_box_draw(lv_event_t *e)
{
    todo_t *s = lv_event_get_user_data(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_current_target(e), &a);
    float cx = (a.x1 + a.x2) / 2.0f, cy = (a.y1 + a.y2) / 2.0f, k = ma_todo_box(s->t);
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.radius = LV_RADIUS_CIRCLE;
    if (k < 1) {   // the empty box first: a grey ring
        r.bg_opa = LV_OPA_TRANSP;
        r.border_color = lv_color_hex(TODO_GREY);
        r.border_width = 2;
        lv_area_t ring = { (int32_t)(cx - TODO_BOX / 2), (int32_t)(cy - TODO_BOX / 2), (int32_t)(cx + TODO_BOX / 2 - 1), (int32_t)(cy + TODO_BOX / 2 - 1) };
        lv_draw_rect(lv_event_get_layer(e), &r, &ring);
    }
    if (k > 0) {
        float d = TODO_BOX * k;
        lv_draw_rect_dsc_init(&r);
        r.radius = LV_RADIUS_CIRCLE;
        r.bg_color = lv_color_hex(ADDED_GREEN);
        lv_area_t f = { (int32_t)(cx - d / 2), (int32_t)(cy - d / 2), (int32_t)(cx + d / 2 - 1), (int32_t)(cy + d / 2 - 1) };
        lv_draw_rect(lv_event_get_layer(e), &r, &f);
    }
    draw_strokes(lv_event_get_layer(e), TICK, 2, ma_todo_tick(s->t), cx - TODO_BOX / 2, cy - TODO_BOX / 2, TODO_BOX, 3,
                 lv_color_white(), LV_OPA_COVER);
}

static void todo_line_draw(lv_event_t *e)
{
    todo_t *s = lv_event_get_user_data(e);
    float p = ma_todo_line(s->t);
    if (p <= 0 || !s->n) return;
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_current_target(e), &a);
    float total = 0;
    for (int i = 0; i < s->n; i++) total += s->lx1[i] - s->lx0[i];
    float want = p * total;
    lv_draw_line_dsc_t ld;
    lv_draw_line_dsc_init(&ld);
    ld.color = lv_color_hex(TODO_GREY);
    ld.width = 2;
    ld.round_start = ld.round_end = 1;
    for (int i = 0; i < s->n && want > 0; i++) {   // line after line, left to right
        float len = s->lx1[i] - s->lx0[i], k = want >= len ? len : want;
        ld.p1.x = (lv_value_precise_t)(a.x1 + s->lx0[i]);
        ld.p2.x = (lv_value_precise_t)(a.x1 + s->lx0[i] + k);
        ld.p1.y = ld.p2.y = (lv_value_precise_t)(a.y1 + s->ly[i]);
        lv_draw_line(lv_event_get_layer(e), &ld);
        want -= len;
    }
}

static void todo_exec(void *var, int32_t t)
{
    todo_t *s = var;
    s->t = t;
    lv_obj_set_style_text_color(s->label, lv_color_mix(lv_color_hex(TODO_GREY), s->ink, (uint8_t)(255 * ma_todo_line(t))), 0);
    if (s->box) lv_obj_invalidate(s->box);
    lv_obj_invalidate(s->label);
}

// at the end the two draw callbacks simply keep drawing the last frame (the filled box, the line
// across, the grey text) whenever LVGL redraws them; nothing runs. The state goes with the label.
static void todo_end(lv_anim_t *a) { todo_exec(a->var, MA_TODO_MS); }   // the last frame, exactly
static void todo_box_gone(lv_event_t *e) { ((todo_t *)lv_event_get_user_data(e))->box = NULL; }
static void todo_gone(lv_event_t *e)
{
    todo_t *s = lv_event_get_user_data(e);
    lv_anim_delete(s, todo_exec);   // deleted mid-animation (the chat cleared): stop first
    if (s->box) lv_obj_remove_event_cb_with_user_data(s->box, todo_box_draw, s);
    free(s);
}

bool ui_micro_todo_done(lv_obj_t *label)
{
    lv_obj_t *bub = label ? lv_obj_get_parent(label) : NULL;
    if (!bub || !lv_obj_is_visible(label) || lv_obj_get_screen(label) != lv_screen_active()) return false;   // nothing seen: skip
    todo_t *s = calloc(1, sizeof(*s));
    if (!s) return false;
    s->label = label;
    s->ink = lv_obj_get_style_text_color(label, 0);
    // room for the box at the bubble's left: the text moves over, the bubble stays as wide as it may
    int32_t pl = lv_obj_get_style_pad_left(bub, 0), room = TODO_BOX + 10;
    lv_obj_set_style_pad_left(bub, pl + room, 0);
    int32_t mw = lv_obj_get_style_max_width(label, 0);
    if (mw != LV_COORD_MAX && mw > room) lv_obj_set_style_max_width(label, mw - room, 0);
    s->box = lv_obj_create(bub);
    lv_obj_remove_style_all(s->box);
    lv_obj_remove_flag(s->box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s->box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s->box, LV_OBJ_FLAG_FLOATING);
    lv_obj_set_size(s->box, TODO_BOX, TODO_BOX);
    lv_obj_set_style_radius(s->box, LV_RADIUS_CIRCLE, 0);
    const lv_font_t *f = lv_obj_get_style_text_font(label, 0);
    int32_t lh = lv_font_get_line_height(f);
    lv_obj_set_pos(s->box, -room, (lh - TODO_BOX) / 2);   // by the first line, in the padding
    lv_obj_update_layout(bub);
    // each line's ends, for the line across: the first and last letter on each row of text
    const char *txt = lv_label_get_text(label);
    uint32_t n = 0;
    for (const char *c = txt; *c; c++) n += ((*c & 0xC0) != 0x80);   // letters (UTF-8)
    int32_t lw = lv_obj_get_content_width(label);
    lv_point_t p, prev = { 0, -1000 };
    for (uint32_t i = 0; i < n && s->n < 8; i++) {
        lv_label_get_letter_pos(label, i, &p);
        if (p.y != prev.y) {   // a new row
            if (s->n) s->lx1[s->n - 1] = (int16_t)(prev.x + 8 > lw ? lw : prev.x + 8);
            s->lx0[s->n] = (int16_t)p.x;
            s->ly[s->n] = (int16_t)(p.y + lh / 2 + 1);
            s->n++;
        }
        prev = p;
    }
    if (s->n) s->lx1[s->n - 1] = (int16_t)(prev.x + 8 > lw ? lw : prev.x + 8);
    lv_obj_add_event_cb(s->box, todo_box_draw, LV_EVENT_DRAW_MAIN_END, s);
    lv_obj_add_event_cb(s->box, todo_box_gone, LV_EVENT_DELETE, s);
    lv_obj_add_event_cb(label, todo_line_draw, LV_EVENT_DRAW_MAIN_END, s);
    lv_obj_add_event_cb(label, todo_gone, LV_EVENT_DELETE, s);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s);
    lv_anim_set_exec_cb(&a, todo_exec);
    lv_anim_set_values(&a, 0, MA_TODO_MS);
    lv_anim_set_duration(&a, MA_TODO_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_linear);
    lv_anim_set_completed_cb(&a, todo_end);
    todo_exec(s, 0);
    lv_anim_start(&a);
    ui_micro_buzz("Success", true);
    return true;
}

// ---- slider detents (owner, 17 Dec 1:04 PM): an esp_timer, like the ticks, so no LVGL timer here
static volatile int s_det_pend;
static esp_timer_handle_t s_det_t;
static bool s_det_running;
static int det_step(int v, int lo, int hi) { return hi > lo ? (int)((long)(v - lo) * 100 / (hi - lo)) : 0; }
static void detent_tick(void *arg)
{
    (void)arg;
    int pend = s_det_pend;
    int act = hl_detent_tick(&pend, haptic_busy());   // one tick per step; one still playing: this one dropped, never queued
    s_det_pend = pend;
    if (act == HL_DET_IDLE) { esp_timer_stop(s_det_t); s_det_running = false; return; }
    if (act == HL_DET_DROP) { haptic_skipped(); return; }
    haptic_click("detent", false);   // Selection's tap (owner, 17 Dec 2:01 PM), vibration only, no clack
}
void ui_detent_begin(ui_detent_t *d, int v, int lo, int hi) { d->last = det_step(v, lo, hi); }
void ui_detent_move(ui_detent_t *d, int v, int lo, int hi)
{
    int st = det_step(v, lo, hi), n = st - d->last;
    d->last = st;
    s_det_pend = hl_detent_pending(s_det_pend, n < 0 ? -n : n, UI_DETENT_MAX);
    if (!s_det_pend) return;
    if (!s_det_t) {
        const esp_timer_create_args_t a = { .callback = detent_tick, .name = "detent" };
        if (esp_timer_create(&a, &s_det_t) != ESP_OK) return;
    }
    if (!s_det_running) {
        s_det_running = true;
        detent_tick(NULL);   // the first one now, not a tick later
        esp_timer_start_periodic(s_det_t, UI_DETENT_GAP_MS * 1000);
    }
}
void ui_detent_end(void) { s_det_pend = 0; }
