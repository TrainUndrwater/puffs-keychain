// Force (29 Dec): a push
// or a roll of the fingertip, by how fast the touch chip's own signal climbs (touch_sig.c, touch_sig_logic.h).
//   Teach     40 presses, one thing asked at a time, where the dot is (30 Dec): firm holds, pushes on landing, taps, slides; no pop. Each
//             one's whole map is recorded, the rule comes from the record, on the Mac
//   Practice  a push pops, as it does everywhere, and a card springs up
//   Feel      the four pops (ui_micro.c): a tap plays one and it's THE pop from then on (29 Dec)
// It opens on Teach till it was taught, then on Practice. While either runs no touch is read but by them: a swipe (two in Teach), a while with no
// finger, sleep, a call or an alert ends it, and the buttons are there. Nothing runs while it's closed.
#include "ui_gone.h"
#include "force_app.h"
#include <stdio.h>
#include <string.h>
#include "avatar.h"             // avatar_rest_stage
#include "cam_alert.h"          // cam_alert_showing
#include "gesture_physics.h"
#include "live.h"
#include "nvs.h"
#include "press_force.h"         // the pop of a push
#include "touch_sig.h"
#include "ui_micro.h"
#include "ui_press.h"
#include "use_log.h"
#include "watch.h"              // watch_active

LV_FONT_DECLARE(inter_semibold_26);
LV_FONT_DECLARE(inter_semibold_22);

#define RING_CY  236
#define RING_D   168
#define RING_GAP 7                        // degrees off each end of a part
#define CARD_W   168
#define CARD_H   92
#define TICK_MS  16
#define PILL_Y   372
#define PARTS    4
#define DOT_D    92                       // where Teach asks for the finger
#define FULL     (PARTS * 1000)           // the ring, thousandths of a part
#define BACK_MS  500                      // it runs back slowly, to be seen

enum { FM_TEACH, FM_PRACTICE, FM_FEEL, FM_PICK, FM_PICKS = FM_PICK };  // PICK: neither runs, the buttons show
static lv_obj_t *s_panel, *s_part[PARTS], *s_ask, *s_card, *s_card_l, *s_mode[FM_PICKS], *s_mode_l[FM_PICKS], *s_dot, *s_feel[UI_POPS], *s_feel_l[UI_POPS], *s_done, *s_done_l;
static lv_obj_t *s_count, *s_hint, *s_leave;   // how many popped; the live number, or which press; how to leave
static lv_timer_t *s_tick;
static bool s_open;
static int s_now_mode = FM_PICK;
static bool s_asked;                      // the chip is asked
static bool s_taught;                     // the round with the maps was done
static unsigned s_seen_pops;
static int s_fill, s_drawn = -1;
static float s_card_k;                    // the card, thousandths of its size; 0 hidden
static int s_cx, s_cy;

static void taught_load(void)
{
    nvs_handle_t h;
    uint8_t v = 0;
    if (nvs_open("puffs", NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, "force_maps", &v); nvs_close(h); }
    s_taught = v == 1;
}
static void taught_save(void)
{
    s_taught = true;
    nvs_handle_t h;
    esp_err_t e = nvs_open("puffs", NVS_READWRITE, &h);
    if (e == ESP_OK) { e = nvs_set_u8(h, "force_maps", 1); if (e == ESP_OK) e = nvs_commit(h); nvs_close(h); }
    if (e != ESP_OK) use_log("force: that it was taught couldn't be kept (%d)", (int)e);
}

// ------------------------------------------------------------------ the card that pops
static void card_apply(void *o, int32_t k)
{
    (void)o;
    s_card_k = (float)k;
    int w = CARD_W * k / 1000, h = CARD_H * k / 1000;
    lv_obj_set_size(s_card, w, h);
    lv_obj_set_pos(s_card, s_cx - w / 2, s_cy - h / 2);
}
static void card_gone(void *o) { (void)o; s_card_k = 0; lv_obj_add_flag(s_card, LV_OBJ_FLAG_HIDDEN); }
static void card_up(int x, int y)
{
    s_cx = LV_CLAMP(100, x, 366);
    s_cy = LV_CLAMP(152, y - 78, 330);   // over the finger, not under it
    card_apply(NULL, 600);
    lv_obj_remove_flag(s_card, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_card);
    gp_spring(&s_card_k, card_apply, NULL, 600, 1000, 0, 0.25f, 0.62f);
}
static void card_down(void)
{
    if (s_card_k > 0) gp_spring(&s_card_k, card_apply, card_gone, s_card_k, 600, 0, 0.16f, 1.0f);
}

// ------------------------------------------------------------------ the modes
static void words(lv_obj_t *l, const char *t) { if (strcmp(lv_label_get_text(l), t)) lv_label_set_text(l, t); }
static void ring_set(int fill)            // only the parts that change are drawn again
{
    if (fill == s_drawn) return;
    s_drawn = fill;
    for (int i = 0; i < PARTS; i++) lv_arc_set_value(s_part[i], LV_CLAMP(0, fill - i * 1000, 1000));
}
static int s_ring_d = RING_D;
static void ring_size(float size)            // the sign and the push, on the ring
{
    const int d = (int)(RING_D * size + 0.5f);
    if (s_ring_d == d) return;
    s_ring_d = d;
    for (int i = 0; i < PARTS; i++) {
        lv_obj_set_size(s_part[i], d, d);
        lv_obj_set_pos(s_part[i], 233 - d / 2, RING_CY - d / 2);
    }
}
static void feel_look(void)               // the picked one is white
{
    for (int i = 0; i < UI_POPS; i++) {
        const bool on = i == ui_micro_pop();
        lv_obj_set_style_bg_color(s_feel[i], lv_color_hex(on ? 0xFFFFFF : 0x2C2C2E), 0);
        lv_obj_set_style_text_color(s_feel_l[i], on ? lv_color_black() : lv_color_white(), 0);
    }
}
static void feel_cb(lv_event_t *e)        // down plays it, as a push does; up is the second half of the one that has it
{
    const lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) { ui_micro_pop_try((int)(intptr_t)lv_event_get_user_data(e)); feel_look(); }
    else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) ui_micro_pop_lift();
}
static void mode_set(int mode)
{
    const bool feel = mode == FM_FEEL;
    if (!feel) ui_micro_pop_keep();
    tsig_stop();
    s_now_mode = mode;
    s_asked = false;
    s_seen_pops = 0;
    card_down();
    words(s_ask, feel ? ui_micro_pop_quiet() ? "Quiet hours:\nnothing buzzes now" : "Tap to feel one.\nThe white one is used" : mode == FM_PICK ? s_taught ? "Practice, or\nteach it again" : "Teach it first" : "One moment");
    words(s_count, "");
    words(s_hint, "");
    words(s_leave, mode == FM_PICK || feel ? "" : mode == FM_TEACH ? "" : "Swipe to stop");
    ring_set(s_fill = 0);
    ring_size(press_force_practice(0, 0, 0, 0, -1, -1, 0));
    for (int i = 0; i < FM_PICKS; i++) lv_obj_set_flag(s_mode[i], LV_OBJ_FLAG_HIDDEN, mode != FM_PICK);   // (no button could be pressed)
    for (int i = 0; i < PARTS; i++) lv_obj_set_flag(s_part[i], LV_OBJ_FLAG_HIDDEN, feel || mode == FM_TEACH);
    lv_obj_add_flag(s_dot, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < UI_POPS; i++) lv_obj_set_flag(s_feel[i], LV_OBJ_FLAG_HIDDEN, !feel);
    lv_obj_set_flag(s_done, LV_OBJ_FLAG_HIDDEN, !feel);
    if (feel) feel_look();
}
static void mode_cb(lv_event_t *e) { mode_set((int)(intptr_t)lv_event_get_user_data(e)); }

static int pct(int thousandths) { return (thousandths + 5) / 10; }
static void live_number(const tsig_try_t *n)   // over the resting finger, ten times a second: readable
{
    static int8_t skip;
    if (skip-- > 0) return;
    skip = 5;
    char b[32];
    snprintf(b, sizeof(b), "+%d%%   %d px", pct(n->signal), n->shift / 10);
    words(s_hint, b);
}
static void taught(int total)             // all of them; how many were ever marked
{
    taught_save();
    mode_set(FM_PICK);
    char b[40];
    words(s_ask, "All done,\nthank you");
    snprintf(b, sizeof(b), "Saved. %d presses in all", total);
    words(s_hint, b);
    ring_set(FULL);
}
static void teach_words(const tsig_try_t *n)   // one thing at a time, and where; asked again, the same in other words
{
    static const char *const DO[TM_KINDS][2] = {
        [TM_PUSH]  = { "Rest lightly,\nthen push hard", "Rest lightly a second,\nthen push hard" },
        [TM_FIRM]  = { "Rest firmly,\nthen push harder", "Rest firmly a second,\nthen push harder" },
        [TM_NOW]   = { "Push hard the moment\nyou touch", "Push hard at once,\nstay a moment" },
        [TM_HOLD]  = { "Hold firmly and still\nfor 2 seconds", "Hold firmly and still,\ncount to two" },
        [TM_TAP]   = { "One quick,\nfirm tap", "One short,\nfirm tap" },
        [TM_SLIDE] = { "Press firmly and\nslide to the side", "" },
    };
    const int asked = tm_now(&n->asks);
    if (!asked) return;                   // that was the last one: its end comes with the next look
    char b[32];
    int x, y;
    tm_place(&n->asks, &x, &y);
    lv_obj_set_pos(s_dot, x - DOT_D / 2, y - DOT_D / 2);
    lv_obj_remove_flag(s_dot, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_opa(s_dot, n->state == TSIG_ON ? LV_OPA_COVER : LV_OPA_TRANSP, 0);   // it sees the finger
    snprintf(b, sizeof(b), "%d of %d\nSwipe twice to stop", n->asks.n + 1, n->asks.of);
    words(s_ask, n->state == TSIG_LIFT ? "Lift your finger" : DO[asked][n->why == TM_AGAIN && asked != TM_SLIDE]);
    words(s_leave, b);
}
static bool covered(void) { return avatar_rest_stage() || live_busy() || cam_alert_showing() || watch_active(); }   // the glass is theirs
static void tick(lv_timer_t *t)
{
    (void)t;
    if (s_now_mode == FM_PICK || s_now_mode == FM_FEEL || lv_obj_get_style_translate_y(s_panel, 0)) return;   // sliding: the slide has the frame to itself
    if (covered()) { mode_set(FM_PICK); return; }
    const bool teach = s_now_mode == FM_TEACH;
    if (!s_asked) { s_asked = teach ? tsig_teach() : tsig_try(); return; }   // (what ran before may still be on its way out)
    tsig_try_t n = tsig_trying();
    if (n.state == TSIG_DONE || n.state == TSIG_FAILED) {
        if (n.state == TSIG_DONE && teach && !tm_now(&n.asks)) { taught(n.total); return; }
        mode_set(FM_PICK);
        if (n.state == TSIG_FAILED) words(s_ask, "No signal");
        return;
    }
    if (teach) {                          // no buzz: the record is of the finger alone
        if (n.state == TSIG_ON) lv_display_trigger_activity(NULL);
        if (n.state != TSIG_STARTING) teach_words(&n);
        return;
    }
    ring_size(press_force_practice(n.press, n.pops, n.level, n.climb, n.state == TSIG_ON ? n.ms : -1, n.rests, TICK_MS));   // the buzzes too, as everywhere
    if (n.pops != s_seen_pops) { s_seen_pops = n.pops; card_up(233, 0); }
    if (n.state == TSIG_ON) lv_display_trigger_activity(NULL);   // no touch is read: this is one
    else card_down();
    int to = n.state == TSIG_ON ? LV_MIN(n.climb * FULL / 1000, FULL) : 0;
    s_fill = to >= s_fill ? to : LV_MAX(to, s_fill - FULL * TICK_MS / BACK_MS);   // full is a pop
    ring_set(s_fill);
    if (n.state == TSIG_STARTING) return;
    char b[48];
    if (n.state == TSIG_LIFT) words(s_ask, "Lift your finger");
    if (n.state == TSIG_ON) live_number(&n);
    if (n.state != TSIG_LIFT) words(s_ask, "Rest your finger,\nthen push");
    snprintf(b, sizeof(b), "%u popped\n%u didn't", n.pops, n.quiet);
    words(s_count, b);
    if (n.state != TSIG_ON) words(s_hint, !(n.pops + n.quiet) ? "" : n.marked == 1 ? "Saved as a push" : n.marked ? "Saved: not a push" : n.popped ? "Not a push? Tap once" : "Missed one? Click or tap");
}

// ------------------------------------------------------------------ the screen
static lv_obj_t *text(lv_obj_t *par, const lv_font_t *f, uint32_t c, int x, int y, int w)
{
    lv_obj_t *l = lv_label_create(par);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(c), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(l, w);
    lv_obj_set_pos(l, x - w / 2, y);
    lv_label_set_text(l, "");
    return l;
}
static lv_obj_t *shape(lv_obj_t *par, int x, int y, int w, int h, uint32_t bg)
{
    lv_obj_t *o = lv_obj_create(par);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    return o;
}
static lv_obj_t *pill(lv_obj_t *par, int mode, int x, int y, int w, const char *t, lv_obj_t **l)
{
    lv_obj_t *b = shape(par, x, y, w, 48, 0x2C2C2E);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, mode_cb, LV_EVENT_CLICKED, (void *)(intptr_t)mode);
    ui_press_add(b);
    *l = lv_label_create(b);
    lv_obj_set_style_text_font(*l, &inter_semibold_22, 0);
    lv_obj_set_style_text_color(*l, lv_color_white(), 0);
    lv_label_set_text(*l, t);
    lv_obj_center(*l);
    return b;
}
void forceapp_build(lv_obj_t *panel)
{
    s_panel = panel;
    lv_obj_set_style_bg_color(panel, lv_color_black(), 0);
    s_ask = text(panel, &inter_semibold_26, 0xFFFFFF, 233, 62, 330);
    for (int i = 0; i < PARTS; i++) {
        lv_obj_t *a = s_part[i] = lv_arc_create(panel);
        lv_obj_remove_style_all(a);
        lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(a, RING_D, RING_D);
        lv_obj_set_pos(a, 233 - RING_D / 2, RING_CY - RING_D / 2);
        lv_arc_set_rotation(a, 270);      // from the top, clockwise
        lv_arc_set_bg_angles(a, 90 * i + RING_GAP, 90 * (i + 1) - RING_GAP);
        lv_arc_set_range(a, 0, 1000);
        lv_arc_set_value(a, 0);
        for (int k = 0; k < 2; k++) {
            lv_style_selector_t part = k ? LV_PART_INDICATOR : LV_PART_MAIN;
            lv_obj_set_style_arc_width(a, 12, part);
            lv_obj_set_style_arc_color(a, lv_color_hex(k ? 0xFFFFFF : 0x3A3A3C), part);
            lv_obj_set_style_arc_rounded(a, true, part);
        }
    }
    s_mode[FM_TEACH] = pill(panel, FM_TEACH, 129, PILL_Y, 92, "Teach", &s_mode_l[FM_TEACH]);
    s_mode[FM_PRACTICE] = pill(panel, FM_PRACTICE, 229, PILL_Y, 108, "Practice", &s_mode_l[FM_PRACTICE]);
    s_mode[FM_FEEL] = pill(panel, FM_FEEL, 233 - 48, RING_CY - 24, 96, "Feel", &s_mode_l[FM_FEEL]);
    static const char *const NAME[UI_POPS] = { "Double", "Hard", "Down + up", "Tick + hard" };
    for (int i = 0; i < UI_POPS; i++) {
        lv_obj_t *b = s_feel[i] = shape(panel, i % 2 ? 239 : 79, 160 + i / 2 * 92, 148, 80, 0x2C2C2E);
        lv_obj_set_style_radius(b, 28, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE | UI_PRESS_OWN_HAPTIC);   // (its own buzz alone)
        lv_obj_add_event_cb(b, feel_cb, LV_EVENT_ALL, (void *)(intptr_t)i);
        s_feel_l[i] = lv_label_create(b);
        lv_obj_set_style_text_font(s_feel_l[i], &inter_semibold_22, 0);
        lv_label_set_text(s_feel_l[i], NAME[i]);
        lv_obj_center(s_feel_l[i]);
    }
    s_done = pill(panel, FM_PICK, 233 - 54, PILL_Y, 108, "Done", &s_done_l);
    s_count = text(panel, &inter_semibold_22, 0xFFFFFF, 233, RING_CY - 28, 136);
    s_hint = text(panel, &inter_semibold_22, 0xFFFFFF, 233, 336, 330);
    s_leave = text(panel, &inter_semibold_22, 0x8E8E93, 233, 384, 220);
    s_dot = shape(panel, 0, 0, DOT_D, DOT_D, 0xFFFFFF);
    lv_obj_set_style_border_width(s_dot, 4, 0);
    lv_obj_set_style_border_color(s_dot, lv_color_white(), 0);
    lv_obj_add_flag(s_dot, LV_OBJ_FLAG_HIDDEN);
    s_card = shape(panel, 0, 0, CARD_W, CARD_H, 0xFFFFFF);
    lv_obj_set_style_bg_opa(s_card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_card, 28, 0);
    s_card_l = lv_label_create(s_card);
    lv_obj_set_style_text_font(s_card_l, &inter_semibold_26, 0);
    lv_obj_set_style_text_color(s_card_l, lv_color_black(), 0);
    lv_label_set_text(s_card_l, "Pop");
    lv_obj_center(s_card_l);
    lv_obj_add_flag(s_card, LV_OBJ_FLAG_HIDDEN);
}
void forceapp_shown(void)
{
    if (s_open) return;
    s_open = true;
    taught_load();
    mode_set(s_taught ? FM_PRACTICE : FM_TEACH);
    s_tick = lv_timer_create(tick, TICK_MS, NULL);
}
void forceapp_hidden(void)
{
    if (!s_open) return;
    s_open = false;
    ui_micro_pop_keep();
    s_now_mode = FM_PICK;
    tsig_stop();
    if (s_tick) { lv_timer_delete(s_tick); s_tick = NULL; }
    gp_spring_stop(&s_card_k);
    card_gone(NULL);
}
void forceapp_freed(void)
{
    GONE(s_panel); GONE(s_part); GONE(s_ask); GONE(s_card); GONE(s_card_l); GONE(s_mode); GONE(s_mode_l); GONE(s_dot);
    GONE(s_feel); GONE(s_feel_l); GONE(s_done); GONE(s_done_l); GONE(s_count); GONE(s_hint); GONE(s_leave); GONE(s_tick);
    s_drawn = -1;
    s_ring_d = RING_D;
}
