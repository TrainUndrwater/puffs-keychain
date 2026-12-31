// press_force.c: see press_force.h
#include "press_force.h"
#include "esp_timer.h"
#include "haptic.h"
#include "push_motion.h"
#include "home_picker_logic.h"   // when a finger rests: the same everywhere
#include "nvs.h"
#include "touch_note.h"
#include "touch_sig.h"
#include "ui_micro.h"
#include "use_log.h"
#define NS "press"
#define LOOK_MS 5
#define NEAR_POP 900                      // of 1000: from here the picture stands, so no frame is under way as it pops
static lv_timer_t *s_t;
static void (*s_then)(int how);
static int64_t s_down;
static bool s_asked;                      // the chip is, or was, asked about this touch
static int64_t s_ask_at;
static lv_point_t s_at;
static int8_t s_on = -1;
#define PRESS_PLAIN_MS 500                // "Push to switch" is off: a hold of this long
#define PRESS_ASK_MS   50                 // the chip is still at the press before: asked again this soon

bool press_force_on(void)
{
    if (s_on < 0) {
        nvs_handle_t h;
        uint8_t on = 1;
        if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, "on", &on); nvs_close(h); }
        s_on = on != 0;
    }
    return s_on;
}
void press_force_set(bool on)
{
    nvs_handle_t h;
    s_on = on;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) { nvs_set_u8(h, "on", on); nvs_commit(h); nvs_close(h); }
    use_log("press: push on home %s", on ? "on" : "off");
}
void press_force_was(const char *what) { tsig_press_was(what); }
// How late a pop comes: from the read that told it, to this task, to the motor, to the first frame after (29 Dec)
static int s_act;                         // 1: asked for, 2: this press
static uint32_t s_pop_us, s_seen_us, s_frame_us;
static bool s_lift, s_half;               // the finger that popped is still down; TICK's tick was given
static volatile bool s_buzzed;             // this press's buzz went out already, from the chip's task
static void buzz_cb(void) { s_buzzed = true; ui_micro_hold_card(); }
#define HALF_NEAR 500                      // of 1000: TICK's tick
static bool press_force_pop(void)
{
    if (s_buzzed) { s_buzzed = false; return true; }
    return ui_micro_hold_card();
}
static void frame_cb(lv_event_t *e) { (void)e; if (s_seen_us && !s_frame_us) s_frame_us = (uint32_t)esp_timer_get_time() | 1; }
static void say_cb(lv_timer_t *t)
{
    (void)t;
    const uint32_t m = haptic_drive_at();
    use_log("pop: %d, told to seen %d ms, motor %d, first frame %d", ui_micro_pop(), (int)(s_seen_us - s_pop_us) / 1000,
            m && (int32_t)(m - s_pop_us) >= 0 ? (int)(m - s_pop_us) / 1000 : -1, s_frame_us ? (int)(s_frame_us - s_pop_us) / 1000 : -1);
    s_seen_us = 0;
}
static void popped(int how)
{
    static bool hooked;
    if (!hooked) { lv_display_add_event_cb(lv_display_get_default(), frame_cb, LV_EVENT_RENDER_READY, NULL); hooked = true; }
    s_seen_us = (uint32_t)esp_timer_get_time() | 1;
    s_pop_us = how == PRESS_PUSH && s_act != 2 ? (uint32_t)(s_down + tsig_pressing().ms * 1000LL) : s_seen_us;
    s_frame_us = 0;
    s_lift = true;
    lv_timer_t *t = lv_timer_create(say_cb, 400, NULL);
    lv_timer_set_repeat_count(t, 1);
}
static void over(int how, const char *was)   // the one way out
{
    void (*then)(int) = s_then;
    s_then = NULL;
    if (then && how != PRESS_OFF) popped(how);
    if (s_asked) {
        tsig_press_stop();
        if (was) tsig_press_was(was);
    }
    if (then) then(how);
    s_buzzed = false;
}
static void press_force_end(void) { if (s_then) { s_then = NULL; over(PRESS_OFF, "none"); } }
static bool finger(void)
{
    lv_indev_t *in = lv_indev_get_next(NULL);
    while (in && lv_indev_get_type(in) != LV_INDEV_TYPE_POINTER) in = lv_indev_get_next(in);
    return in && lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED;
}
// A test's push, over Wi-Fi: the next one that rests climbs to a pop by itself, as the chip can't feel a made-up finger
#define ACT_MS 350
#define ACT_REST_MS 1500               // it rests this long first: light, or almost a push
static bool s_act_firm;
void press_force_act(bool firm) { s_act = 1; s_act_firm = firm; }
static int press_rests(void)               // pm_rests; -1 too where the chip isn't looking
{
    if (s_act == 2) return 1;
    const tsig_press_t p = tsig_pressing();
    return s_asked && p.why == PF_ON ? p.rests : -1;
}
static int press_force_near(void)
{
    if (!s_then) return 0;
    if (s_act == 2) return LV_CLAMP(0, (int)((esp_timer_get_time() - s_down) / 1000 - ACT_REST_MS) * 1000 / ACT_MS, 1000);
    return s_asked ? tsig_pressing().near : 0;
}
static int pressed(void)                   // how far the finger presses (pm_pressed)
{
    if (!s_then) return 0;
    if (s_act == 2) return pm_pressed(1, s_act_firm ? 950 : press_force_near(), 0);
    const tsig_press_t p = tsig_pressing();
    return s_asked && p.why == PF_ON ? pm_pressed(p.signal, p.near, tr_rule().now) : 0;
}
static bool press_force_stands(void)        // it pops now, or the next moment: no frame it would wait for
{
    return s_then && s_act != 2 && s_asked && (tsig_pressing().why == PF_PUSHED || tsig_pressing().near >= NEAR_POP);
}
static void look(lv_timer_t *t)
{
    (void)t;
    if (s_asked && tsig_press_dead()) { over(PRESS_OFF, NULL); return; }
    if (s_lift && !finger()) { s_lift = false; ui_micro_pop_lift(); }
    if (!s_then) { if (!s_lift && (!s_asked || tsig_pressing().back)) lv_timer_pause(s_t); return; }   // (looked after till the chip is back)
    if (!finger()) { over(PRESS_OFF, "none"); return; }
    if (s_act == 2 && press_force_near() >= 1000) { over(PRESS_PUSH, "none"); return; }
    if (s_asked) {
        const tsig_press_t p = tsig_pressing();
        const int why = p.why;
        if (!s_half && why == PF_ON && p.near >= HALF_NEAR) { s_half = true; ui_micro_pop_half(); }
        if (why == PF_PUSHED) { over(PRESS_PUSH, NULL); return; }   // (what became of it is said later, or it was right)
        if (why != PF_ON && s_act != 2) { over(PRESS_OFF, "none"); return; }   // it moved, left, or rested to the end: nothing
    }
    const int64_t now = esp_timer_get_time();
    if (s_asked || s_act == 2) return;    // it may rest: only a push is one
    if (!press_force_on()) { if (now - s_down >= PRESS_PLAIN_MS * 1000LL) over(PRESS_HOLD, "held"); return; }
    if (now - s_down >= PF_MOST_MS * 1000LL) { over(PRESS_OFF, NULL); return; }
    if (now - s_ask_at < PRESS_ASK_MS * 1000LL) return;
    s_ask_at = now;
    s_asked = tsig_press((int)((now - s_down) / 1000), s_at.x, s_at.y);
}
static void press_force_start(int ms_down, lv_point_t at, void (*then)(int how))
{
    if (s_then) return;
    s_down = esp_timer_get_time() - ms_down * 1000LL;
    s_then = then;
    s_lift = s_half = s_buzzed = false;
    tsig_press_pop(buzz_cb);
    s_act = s_act == 1 ? 2 : 0;
    s_at = at;
    s_ask_at = esp_timer_get_time();
    s_asked = press_force_on() && tsig_press(ms_down, at.x, at.y);
    if (!s_t) s_t = lv_timer_create(look, LOOK_MS, NULL);
    lv_timer_reset(s_t);
    lv_timer_resume(s_t);
}

// ------------------------------------------------------------------ on anything (press_force_arm), and home (press_force_touch)
static const press_kind_t *s_k;           // what the finger is on, till it moved, left or was answered; NULL: nothing
static lv_obj_t *s_o;
static bool s_mine;                       // an armed thing: LVGL sends it its events
static lv_indev_t *s_in;
static lv_timer_t *s_look_t;
static lv_point_t s_p0, s_was_at;
static int64_t s_landed;
static bool s_looks;                      // the chip is looking

#define GIVE_MS 16
static const press_kind_t *s_give_k;      // what gives now, or eases back
static lv_obj_t *s_give_o;
static pm_t s_give;
static float s_gave;
static lv_timer_t *s_give_t;
static void give_off(bool say)
{
    const press_kind_t *k = s_give_k;
    s_give_k = NULL;
    if (s_give_t) lv_timer_pause(s_give_t);
    if (k && say && k->ready) k->ready(s_give_o, false);
}
static void give_cb(lv_timer_t *t)
{
    (void)t;
    const press_kind_t *k = s_give_k;
    if (!k) { give_off(false); return; }
    const bool on = s_looks;
    if (on && press_force_stands()) return;
    const bool may = on && !(k->no && k->no());   // (something came up while it rested: a push would open nothing)
    const float e = pm_step(&s_give, may ? pressed() : 0, GIVE_MS, press_rests());
    if (e != s_gave) {
        s_gave = e;
        if (k->give) k->give(s_give_o, pm_size(e, k->most));
    }
    if (!on && e <= 0 && s_give_k) give_off(true);
}
static void give_on(void)
{
    if (s_give_k && s_give_o == s_o) return;   // it was still easing back: on from there
    if (s_give_k) {
        if (s_gave > 0 && s_give_k->give) s_give_k->give(s_give_o, 1);
        give_off(true);
    }
    s_give_k = s_k;
    s_give_o = s_o;
    s_give = (pm_t){ 0 };
    s_gave = 0;
    if (s_k->ready) s_k->ready(s_o, true);
    if (!s_give_t) s_give_t = lv_timer_create(give_cb, GIVE_MS, NULL);
    lv_timer_resume(s_give_t);
}
static void give_back(void) { if (s_give_k && s_gave <= 0) give_off(true); }   // (else it eases back first: give_cb)
void press_force_left(void)
{
    if (!s_k) return;
    s_k = NULL;
    lv_timer_pause(s_look_t);
    if (!s_looks) return;
    s_looks = false;
    press_force_end();
    give_back();
}
static void answered(int how)             // press_force_start: how it ended
{
    const press_kind_t *k = s_k;
    lv_obj_t *o = s_o;
    s_k = NULL;
    s_looks = false;
    if (!k || how == PRESS_OFF) { give_back(); return; }
    const char *no = k->no ? k->no() : NULL;
    if (!no && s_mine) {                  // the finger counts as gone
        press_force_pop();
        lv_indev_wait_release(s_in);
        if (lv_obj_send_event(o, LV_EVENT_PRESS_LOST, s_in) != LV_RESULT_OK) return;   // (it took itself away)
    }
    if (!no && k->then(o, how)) {
        if (!s_mine) { press_force_pop(); lv_indev_wait_release(s_in); }
        if (s_give_k == k && s_give_o == o) give_off(true);   // it goes on from here
        return;
    }
    use_log("press: a %s that opened nothing: %s", how == PRESS_PUSH ? "push" : "hold", no ? no : "it wasn't ready");
    give_back();
}
static void look_cb(lv_timer_t *t)
{
    lv_timer_pause(t);
    const press_kind_t *k = s_k;
    if (!k) return;
    if (lv_indev_get_state(s_in) != LV_INDEV_STATE_PRESSED || lv_indev_get_scroll_obj(s_in)) { press_force_left(); return; }
    lv_point_t p;
    lv_indev_get_point(s_in, &p);
    const int down = (int)((esp_timer_get_time() - s_landed) / 1000), drift = LV_MAX(LV_ABS(p.x - s_was_at.x), LV_ABS(p.y - s_was_at.y));
    const char *no = k->no ? k->no() : NULL;
    const hp_hold_t h = hp_hold(down, p.x - s_p0.x, p.y - s_p0.y, drift, !no);
    s_was_at = p;
    if (h == HP_WAIT) { lv_timer_set_period(t, HP_LOOK_MS); lv_timer_reset(t); lv_timer_resume(t); return; }   // not long enough, or it isn't still: once more
    const hp_why_t why = h == HP_OFF ? HP_FINE : hp_refuse(s_p0.x, s_p0.y, touch_note_case());
    if (h == HP_OFF || why != HP_FINE) {
        lv_obj_t *o = s_o;
        press_force_left();
        if (k->refused && (no || why != HP_FINE)) k->refused(o, why, no);
        return;
    }
    s_looks = true;
    give_on();
    ui_micro_hold_card_ready();
    press_force_start(down, p, answered);
}
static void touch(lv_obj_t *o, const press_kind_t *k, lv_indev_t *in, bool mine)
{
    press_force_left();
    if (!in) return;
    s_k = k;
    s_o = o;
    s_in = in;
    s_mine = mine;
    lv_indev_get_point(in, &s_p0);
    s_was_at = s_p0;
    s_landed = esp_timer_get_time();
    if (!s_look_t) s_look_t = lv_timer_create(look_cb, HP_READY_MS, NULL);
    lv_timer_set_period(s_look_t, HP_READY_MS);
    lv_timer_reset(s_look_t);
    lv_timer_resume(s_look_t);
}
void press_force_touch(lv_obj_t *o, const press_kind_t *k, lv_indev_t *in) { touch(o, k, in, false); }
static void arm_cb(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target_obj(e);
    const lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_DELETE && s_give_k && s_give_o == o) give_off(false);
    const bool on = s_k && s_mine && s_o == o;
    if (c == LV_EVENT_PRESSED) touch(o, (const press_kind_t *)lv_event_get_user_data(e), lv_indev_active(), true);
    else if (on && c == LV_EVENT_PRESSING) {
        lv_point_t p;
        lv_indev_get_point(s_in, &p);
        if (LV_ABS(p.x - s_p0.x) >= HP_MOVE_PX || LV_ABS(p.y - s_p0.y) >= HP_MOVE_PX) press_force_left();
    } else if (on && (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST || c == LV_EVENT_DELETE)) press_force_left();     // it left, or the thing went
}
void press_force_arm(lv_obj_t *o, const press_kind_t *k)
{
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o, arm_cb, LV_EVENT_ALL, (void *)k);   // (one entry a thing: the Gallery has hundreds)
}
void press_force_disarm(lv_obj_t *o)
{
    if (s_k && s_mine && s_o == o) press_force_left();
    lv_obj_remove_event_cb(o, arm_cb);
}

// ------------------------------------------------------------------ the springs, and Practice
void press_force_spring(void *obj, gp_apply_cb apply, gp_done_cb done, float from, float to)
{
    gp_spring(obj, apply, done, from, to, PM_POP_V * (from - to) / 1000, PM_POP_S, PM_POP_D);
    gp_spring_ahead(PM_AHEAD_MS);
}
void press_force_back(void *obj, gp_apply_cb apply, gp_done_cb done, float from, float to) { gp_spring(obj, apply, done, from, to, 0, PM_BACK_S, PM_BACK_D); }
float press_force_practice(unsigned press, unsigned pops, int signal, int near, int ms, int rests, int dt_ms)
{
    static unsigned press_was, pops_was;
    static bool popped, half;
    static pm_t m;
    if (!press) { press_was = pops_was = 0; popped = half = false; m = (pm_t){ 0 }; }   // it begins
    if (pops != pops_was) { if (pops > pops_was) { s_buzzed = false; press_force_pop(); popped = true; } pops_was = pops; }
    if (popped && ms < 0) { popped = false; ui_micro_pop_lift(); }
    if (press != press_was) { press_was = press; half = false; ui_micro_hold_card_ready(); }
    if (ms >= 0 && !half && !popped && near >= HALF_NEAR) { half = true; ui_micro_pop_half(); }
    return pm_size(pm_step(&m, popped || ms < 0 ? 0 : pm_pressed(signal, near, tr_rule().now), dt_ms, rests), PRESS_MOST);
}
