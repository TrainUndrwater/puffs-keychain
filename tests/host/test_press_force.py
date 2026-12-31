"""press_force.c: a push of a resting finger, never a long press (30 Dec); whatever happens to the chip, a screen hears one answer and only one."""
import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import lvgl_host as H  # noqa: E402

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
PROG = r"""
#include "lvgl.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int LINE;
#define ESP_OK 0
typedef int nvs_handle_t; enum { NVS_READONLY, NVS_READWRITE }; static uint8_t KEPT = 1;
static int nvs_open(const char *n, int m, nvs_handle_t *h) { return 0; } static int nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *v) { *v = KEPT; return 0; }
static int nvs_set_u8(nvs_handle_t h, const char *k, uint8_t v) { KEPT = v; return 0; } static int nvs_commit(nvs_handle_t h) { return 0; } static void nvs_close(nvs_handle_t h) { }
static int64_t US = 9000000; static int64_t esp_timer_get_time(void) { return US; }
static void use_log(const char *f, ...) { }
enum { PF_ON, PF_PUSHED, PF_LIFTED, PF_MOVED, PF_LATE, PF_UNSEEN_END, PF_BROKEN };
#define PF_MOST_MS 8000
typedef struct { unsigned nth; int why, ms, near, signal, rests; bool back; } tsig_press_t;
static int RESTS = 1, SIG = 2100; typedef struct { int climb, shift, now; } tr_rule_t; static tr_rule_t tr_rule(void) { return (tr_rule_t){ 80, 70, 2400 }; } static tsig_press_t P; static bool CAN = true, DEAD; static int ASKED, STOPS; static const char *WAS;
static bool tsig_press(int ms, int x, int y) { ASKED++; WAS = NULL; P = (tsig_press_t){ .why = PF_ON, .rests = RESTS, .signal = SIG }; return CAN; }
static void tsig_press_stop(void) { STOPS++; } static tsig_press_t tsig_pressing(void) { return P; } static void tsig_press_was(const char *w) { WAS = w; }
static void (*BUZZ)(void); static void tsig_press_pop(void (*p)(void)) { BUZZ = p; } static bool tsig_press_dead(void) { bool d = DEAD; if (d) P.back = true; DEAD = false; return d; }
static int POPS, CASE; static bool ui_micro_hold_card(void) { POPS++; return true; } static void ui_micro_hold_card_ready(void) { } static uint32_t haptic_drive_at(void) { return 0; } static int ui_micro_pop(void) { return 2; } static int LIFTS, HALVES; static void ui_micro_pop_lift(void) { LIFTS++; } static void ui_micro_pop_half(void) { HALVES++; } static int touch_note_case(void) { return CASE; }
#include "home_picker_logic.h"
@SRC@
static int DX; static lv_indev_state_t DOWN; static void rd(lv_indev_t *i, lv_indev_data_t *d) { d->state = DOWN; d->point = (lv_point_t){ 233 + DX, 200 }; }
static void shown(lv_display_t *d, const lv_area_t *a, uint8_t *p) { lv_display_flush_ready(d); }
static int HOW, N; static void then(int how) { HOW = how; N++; }
static void go(int ms) { for (int k = 0; k < ms; k += 5) { US += 5000; lv_tick_inc(5); lv_timer_handler(); } }
static float GAVE; static int GIVES, READY, OVER; static void gave(lv_obj_t *o, float size) { GAVE = (1 - size) / 0.12f; GIVES++; }   /* as a share: 1 is all the way (0.88) */
static void ready_cb(lv_obj_t *o, bool on) { if (on) READY++; else OVER++; } static const char *NO; static const char *no_cb(void) { return NO; } static int REFUSED; static void refused_cb(lv_obj_t *o, int w, const char *n) { REFUSED = n ? 100 : w; }
static int A_HOW, A_N, TAPS, LOST; static bool OPENS = true; static bool a_then(lv_obj_t *o, int how) { A_HOW = how; A_N++; return OPENS; } static const press_kind_t KIND = { .then = a_then, .most = PRESS_MOST, .give = gave, .ready = ready_cb, .no = no_cb, .refused = refused_cb }; static void a_ev(lv_event_t *e) { if (lv_event_get_code(e) == LV_EVENT_CLICKED) TAPS++; else LOST++; }
static void a_down(void) { A_HOW = A_N = TAPS = LOST = POPS = ASKED = 0; P = (tsig_press_t){ 0 }; DOWN = LV_INDEV_STATE_PRESSED; }
static void a_up(int how, int pops, int taps, int lost) { P.back = true; DOWN = LV_INDEV_STATE_RELEASED; go(100); DX = 0; if (A_HOW != how || A_N != (how != 0) || POPS != pops || TAPS != taps || LOST != lost) { printf("line %d: how %d n %d pops %d taps %d lost %d", LINE, A_HOW, A_N, POPS, TAPS, LOST); exit(0); } assert(!s_k && !s_then); }
static void begin(void) { HOW = N = STOPS = 0; DOWN = LV_INDEV_STATE_PRESSED; go(230); press_force_start(230, (lv_point_t){ 233, 200 }, then); go(60); assert(!N); }
static void done(int how) { assert(N == 1 && HOW == how); P.back = true; go(40); assert(lv_timer_get_paused(s_t) == (how == PRESS_OFF)); press_force_end(); go(900); assert(N == 1); DOWN = LV_INDEV_STATE_RELEASED; go(60); assert(lv_timer_get_paused(s_t)); /* it waits for the lift of a finger that popped */ }
static int CLOSED; static void closes(lv_event_t *e) { CLOSED++; lv_obj_delete(lv_event_get_current_target_obj(e)); }
int main(void)
{
    lv_init(); lv_display_t *d = lv_display_create(466, 466); static uint8_t buf[466 * 40 * 2] __attribute__((aligned(64))); lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, shown);
    lv_indev_t *in = lv_indev_create(); lv_indev_set_type(in, LV_INDEV_TYPE_POINTER); lv_indev_set_read_cb(in, rd);
    begin(); P.near = 499; go(20); assert(!HALVES); P.near = 500; go(40); assert(HALVES == 1);  /* half way: once */ P.why = PF_PUSHED; go(20); assert(STOPS && !WAS && !LIFTS); done(PRESS_PUSH); assert(LIFTS == 1);                       /* at once */
    press_force_was("slip"); assert(!strcmp(WAS, "slip"));
    begin(); go(5000); assert(!N && !POPS); P.why = PF_PUSHED; go(20); done(PRESS_PUSH);               /* it rests 5 s: nothing; then it pushes */
    begin(); go(3000); DOWN = LV_INDEV_STATE_RELEASED; go(20); done(PRESS_OFF); assert(!POPS);           /* ... or lifts: nothing */
    static const int OFF[] = { PF_MOVED, PF_LIFTED, PF_UNSEEN_END, PF_BROKEN, PF_LATE }; for (int k = 0; k < 5; k++) { begin(); P.why = OFF[k]; go(20); done(PRESS_OFF); }
    begin(); DOWN = LV_INDEV_STATE_RELEASED; go(60); done(PRESS_OFF);
    begin(); press_force_end(); assert(N == 0 && STOPS && !lv_timer_get_paused(s_t)); P.back = true; go(20); assert(lv_timer_get_paused(s_t) && !N); DOWN = LV_INDEV_STATE_RELEASED; go(60);
    begin(); DEAD = true; go(20); done(PRESS_OFF);                                                     /* the chip had to be brought back */
    begin(); press_force_end(); DEAD = true; go(20); assert(!DEAD && N == 0); DOWN = LV_INDEV_STATE_RELEASED; go(60);   /* ... also after the screen went away */
    press_force_act(false); begin(); P.why = PF_UNSEEN_END; go(1100); assert(!N); go(600); done(PRESS_PUSH); begin(); go(900); assert(!N); press_force_end(); P.back = true; DOWN = LV_INDEV_STATE_RELEASED; go(60);   /* a test's: once, though the chip sees no finger */
    CAN = false; ASKED = 0; begin(); go(900); assert(!N && ASKED > 5 && ASKED < 25); CAN = true; go(60); int a0 = ASKED; go(500); assert(ASKED == a0 && !N); P.why = PF_PUSHED; go(20); done(PRESS_PUSH);   /* the chip is still at the press before: asked again, then it can push */
    CAN = false; begin(); go(8100); done(PRESS_OFF); CAN = true;                                       /* it never can: nothing */
    press_force_set(false); ASKED = 0; begin(); go(230); assert(!ASKED && !press_force_on()); done(PRESS_HOLD); assert(!KEPT);
    /* on a thing: arm() */
    press_force_set(true); lv_obj_t *o = lv_button_create(lv_screen_active()); lv_obj_set_size(o, 200, 200); lv_obj_center(o); press_force_arm(o, &KIND); lv_obj_add_event_cb(o, a_ev, LV_EVENT_CLICKED, NULL); lv_obj_add_event_cb(o, a_ev, LV_EVENT_PRESS_LOST, NULL);
#define A(how, pops, taps, lost) do { LINE = __LINE__; a_up(how, pops, taps, lost); } while (0)
    a_down(); go(100); assert(!ASKED); A(0, 0, 1, 0);                                                  /* a tap: the chip is never asked */
    a_down(); go(280); assert(ASKED == 1); P.why = PF_PUSHED; go(20); assert(A_N == 1 && POPS == 1); go(300); A(PRESS_PUSH, 1, 0, 2);   /* a push: one pop, no tap when it lifts (LVGL says PRESS_LOST once more then) */
    /* it follows the finger from the chip's first reading on: a light one a little, a firm one far; let go, it's back; no buzz */
    SIG = 0; GAVE = 0; GIVES = READY = OVER = 0; a_down(); go(280); assert(!GIVES && READY == 1 && !OVER); int k0;
    P.signal = 1500; go(400); assert(fabsf(GAVE - 0.167f) < 0.01f); P.signal = 2300; go(400); assert(GAVE > 0.85f && GAVE < 0.95f); P.signal = 1500; go(400); assert(fabsf(GAVE - 0.167f) < 0.01f);
    go(600); k0 = GIVES; go(3000); assert(GIVES - k0 < 4 && !POPS); P.near = 800; go(300); assert(GAVE > 0.6f); P.near = 0; P.why = PF_LIFTED; DOWN = LV_INDEV_STATE_RELEASED; go(20); assert(!OVER); go(260); assert(fabsf(GAVE) < 1e-4f && OVER == 1); k0 = GIVES; go(300); assert(GIVES == k0 && READY == 1 && OVER == 1); A(0, 0, 1, 0);
    SIG = 2350; a_down(); go(600); float g0 = GAVE; assert(g0 > 0.9f); P.why = PF_PUSHED; go(20); assert(A_N == 1 && POPS == 1 && OVER == 2); k0 = GIVES; go(300); assert(GAVE >= g0 && GIVES == k0); A(PRESS_PUSH, 1, 0, 2);   /* the pop goes on from there */
    SIG = 0; k0 = GIVES; a_down(); go(320); P.why = PF_PUSHED; go(20); assert(A_N == 1 && GIVES == k0 && READY == 3 && OVER == 3); A(PRESS_PUSH, 1, 0, 2); SIG = 2100;   /* hard as it lands: it pops before anything moved; what it needs was made */
    GIVES = 0; a_down(); go(150); A(0, 0, 1, 0); go(700); assert(!GIVES && READY == 3);                    /* a tap: never */
    a_down(); go(60); DX = 12; go(900); assert(!GIVES && READY == 3); A(0, 0, 1, 0);                       /* a swipe: never */
    RESTS = 0; a_down(); go(900); assert(GAVE > 0.5f); go(100); assert(GAVE > 0.5f); P.rests = -1; go(20); const float g1 = GAVE; go(300); assert(g1 < 0.74f && GAVE < 1e-4f); P.rests = 1; go(300); assert(GAVE > 0.5f); P.why = PF_LIFTED; DOWN = LV_INDEV_STATE_RELEASED; go(400); assert(GAVE < 1e-4f && OVER == 4); A(0, 0, 1, 0); RESTS = 1;   /* it drags: back at once, till it's still */
    a_down(); go(900); NO = "a talk"; go(300); assert(GAVE < 1e-4f); P.why = PF_PUSHED; go(20); assert(!A_N && OVER == 5); NO = NULL; A(0, 0, 1, 0);   /* something came up while it rested: back, and a push opens nothing */
    NO = "a talk"; a_down(); go(900); assert(REFUSED == 100 && !ASKED && READY == 5); NO = NULL; A(0, 0, 1, 0);
    OPENS = false; a_down(); go(900); P.why = PF_PUSHED; go(20); assert(A_N == 1 && OVER == 5); go(300); assert(GAVE < 1e-4f && OVER == 6); A(PRESS_PUSH, 1, 0, 2); OPENS = true;   /* it couldn't open: it eases back */
    /* a finger the screen follows itself (home): it hears no events, and no buzz unless it opened */
    a_down(); lv_obj_t *own = lv_screen_active(); go(40); press_force_left(); press_force_touch(own, &KIND, in); go(900); assert(READY == 7 && GAVE > 0.5f); P.why = PF_PUSHED; go(20); assert(A_N == 1 && POPS == 1 && OVER == 7); P.back = true; DOWN = LV_INDEV_STATE_RELEASED; go(100);
    a_down(); go(40); press_force_left(); press_force_touch(own, &KIND, in); go(900); press_force_left(); go(300); assert(GAVE < 1e-4f && OVER == 8 && !A_N); P.back = true; DOWN = LV_INDEV_STATE_RELEASED; go(100);
    a_down(); go(280); BUZZ(); assert(POPS == 1); P.why = PF_PUSHED; go(20); A(PRESS_PUSH, 1, 0, 2);   /* the chip's task buzzed already: once, not twice */
    a_down(); go(280); BUZZ(); P.why = PF_LIFTED; DOWN = LV_INDEV_STATE_RELEASED; go(20); A(0, 1, 1, 0); assert(!s_buzzed);   /* the next one buzzes again */
    a_down(); go(280); P.near = 700; go(400); P.near = 950; go(20); k0 = GIVES; go(100); assert(GIVES == k0 && press_force_stands()); P.why = PF_PUSHED; go(20); A(PRESS_PUSH, 1, 0, 2);   /* about to pop: no frame it would wait for */
    a_down(); go(280); go(5000); assert(!A_N); P.why = PF_PUSHED; go(20); A(PRESS_PUSH, 1, 0, 2);       /* a push after 5 s of rest */
    press_force_set(false); a_down(); go(900); assert(A_N == 1); A(PRESS_HOLD, 1, 0, 2); press_force_set(true);   /* only as Settings says: a plain hold */
    a_down(); go(280); P.why = PF_LIFTED; DOWN = LV_INDEV_STATE_RELEASED; go(20); A(0, 0, 1, 0);       /* it rested and let go: the tap it was */
    a_down(); go(100); DX = 12; go(900); assert(!ASKED); A(0, 0, 1, 0);                                /* it moved: never */
    a_down(); go(280); P.why = PF_MOVED; go(20); go(600); A(0, 0, 1, 0);
    REFUSED = 0; CASE = 900; a_down(); go(600); assert(!ASKED && REFUSED == HP_CARRIED); A(0, 0, 1, 0); CASE = 0;                            /* carried about */
    press_force_act(true); a_down(); go(1200); assert(GAVE > 0.9f && !A_N); go(900); A(PRESS_PUSH, 1, 0, 2);   /* a test's hard one: seen firm, then it pops */
    a_down(); go(280); lv_obj_delete(o); assert(!s_k); P.why = PF_PUSHED; go(300); DOWN = LV_INDEV_STATE_RELEASED; go(60); assert(!A_N && !POPS);   /* the thing went */
    /* a tap that closes the thing it's on, in its own event, as an open drawing does: over, nothing hangs on to it */
    { lv_obj_t *v = lv_obj_create(lv_screen_active()); lv_obj_set_size(v, 466, 466); lv_obj_add_event_cb(v, closes, LV_EVENT_SHORT_CLICKED, NULL); press_force_arm(v, &KIND); go(40); A_N = POPS = TAPS = 0; const int over = OVER, ready = READY;
      DX = 0; P.back = true; DOWN = LV_INDEV_STATE_PRESSED; go(300); assert(READY == ready + 1); P.why = PF_LIFTED; DOWN = LV_INDEV_STATE_RELEASED; go(400); assert(CLOSED == 1 && !s_k && !s_give_k && !A_N && OVER <= over + 1); }
    /* Practice: the same buzzes, the same size */
    #define T(n, press, pops, sig, near, ms, rests) for (int k = 0; k < n; k++) z = press_force_practice(press, pops, sig, near, ms, rests, 16)
    float z; HALVES = LIFTS = POPS = 0; press_force_practice(0, 0, 0, 0, -1, -1, 0); T(1, 1, 0, 0, 0, 80, 1); assert(z == 1); T(20, 1, 0, 1500, 600, 480, 1); assert(HALVES == 1); T(40, 1, 0, 1500, 0, 500, 1); assert(fabsf(z - 0.98f) < 0.001f); T(20, 1, 0, 2399, 0, 900, 1); assert(z < 0.885f);
    T(40, 1, 1, 2399, 1000, 1200, 1); assert(z == 1 && POPS == 1 && !LIFTS); T(2, 1, 1, 0, 0, -1, 1); assert(LIFTS == 1 && POPS == 1); T(20, 2, 1, 1500, 900, 480, 1); assert(HALVES == 2 && z < 1);
    printf("ok"); return 0;
}
"""


class PressForce(unittest.TestCase):
    def test_every_way_out(self):
        if not H.available():
            self.skipTest("no LVGL here")
        src = (FW / "push_motion.h").read_text().replace("#pragma once", "") + (FW / "push_motion.c").read_text().replace('#include "push_motion.h"', "") + "\n".join(x for x in (FW / "press_force.c").read_text().splitlines() if not x.startswith("#include") or "press_force.h" in x)
        self.assertEqual(H.run(PROG.replace("@SRC@", src), FW / "home_picker_logic.c", FW / "gesture_physics.c"), "ok")

    def test_one_push_everywhere(self):       # docs/PUSH.md; test_push_motion.py: no screen has its own
        self.assertIn("press_force_arm(", (FW.parents[1] / "docs" / "PUSH.md").read_text())
        for f in FW.glob("*.c"):
            if f.name not in ("press_force.c", "ui_micro.c"):
                self.assertNotIn("ui_micro_hold_card(", f.read_text(), f.name)      # twice cut the first short (29 Dec 8:20 PM)

    def test_the_buzz_waits_for_nothing(self):   # 29 Dec 8:53 PM, two real pushes: 25 and 37 ms, all of it the screen's task drawing
        t = (FW / "touch_sig.c").read_text()
        i = t.index("s_press_pop();")
        self.assertLess(t.index("why = pf_feed(&f, ms, &k, x, y);"), i)
        self.assertLess(i, t.index("press_say(why, ms, f.p.near, false);"))
        self.assertIn("if (on && press_force_stands()) return;", (FW / "press_force.c").read_text())

    def test_wired(self):
        n = (FW / "nav.c").read_text()
        self.assertIn('"press_force.c"', (FW / "CMakeLists.txt").read_text())
        self.assertIn('"Push to switch"', n)
        self.assertIn("sw == s_set_push) press_force_set(on);", n)
        self.assertIn('press_force_was("slip")', n)
        self.assertIn("press_force_touch(s_home, &HOME_PUSH, lv_indev_active());", n)
        u = (FW / "ui_fps.c").read_text()
        self.assertLess(u.index("if (tsig_on()) { d->state = LV_INDEV_STATE_RELEASED;"), u.index("tsig_press_says("))
        for f in FW.glob("*.c"):             # one place talks to the chip's signal for a screen
            if f.name not in ("press_force.c", "touch_sig.c"):
                self.assertNotIn("tsig_press(", f.read_text(), f.name)


if __name__ == "__main__":
    unittest.main()
