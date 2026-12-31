"""Force (29 Dec) and the
record of touches on home: Teach's 18 presses and the limit it keeps, Practice's pop, and both in the build."""
import os
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

import lvgl_host as H

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path.insert(0, str(ROOT / "tools"))
read = lambda n: (FW / n).read_text()  # noqa: E731
TOUCH = r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "touch_note_logic.h"
static tn_t t; static char s[240]; static int64_t now = 1000000;
static int longest;
static int touch(int what, int ms, int move, bool made)
{
    now += 2000000;
    for (int i = 0; i <= ms; i += 20) { tn_read(&t, true, 100 + move * i / ms, 200, (uint8_t)(10 + i / 100), 1, made, now + i * 1000); if (!i) tn_home(&t, TN_TAP); if (i == 100) tn_home(&t, what); int16_t g[3] = { 0, (int16_t)(i > 200 ? -120 : 7), 1000 }; assert(tn_look(&t, now + i * 1000) == (!made && i < TN_LOOK_MS)); if (tn_look(&t, now + i * 1000)) tn_moved(&t, g); }
    now += ms * 1000LL;
    tn_read(&t, false, 0, 0, 0, 0, made, now);
    int n = tn_line(&t, now, s, sizeof s); if (n > longest) longest = n; return n;
}
int main(void) {
    uint8_t d[10] = { 6, 1, 2, 3, 77, 0x82, 0xAB }, a = 0, n = 0;
    assert(tn_report(d, 10, &a, &n) && a == 77 && n == 2);
    d[5] = 0; assert(tn_report(d, 10, &a, &n) && !a && !n);
    d[6] = 0; assert(!tn_report(d, 10, &a, &n) && !tn_report(d, 4, &a, &n) && !tn_report(NULL, 10, &a, &n));
    t.woke = 500000;
    assert(!touch(TN_TAP, 100, 0, false) && !touch(TN_HOLD, 400, 0, true));          /* short; our own stroke */
    assert(touch(TN_HOLD, 400, 40, false) > 0);
    assert(strstr(s, "hold, 400 ms, case 127 mg, at 100,200, moved 16/30/40 px, points 1, 2.0 s after a touch"));
    tn_read(&t, true, 1, 1, 1, 1, false, now += 5000000);                            /* another screen's: never told */
    tn_read(&t, false, 0, 0, 0, 0, false, now += 900000);
    assert(!tn_line(&t, now, s, sizeof s));
    int taps = 0, holds = 0;
    for (int i = 0; i < 40; i++) taps += touch(TN_DRAG, 200, 60, false) > 0;
    for (int i = 0; i < 40; i++) holds += touch(TN_HOLD, 400, 0, false) > 0;
    assert(taps == TN_HOUR_REST && holds == TN_HOUR - TN_HOUR_REST - 1);             /* holds still found room, 20 in all */
    now += 3600LL * 1000000;
    assert(touch(TN_ALMOST, 260, 0, false) > 0 && strstr(s, "almost a hold"));
    assert(longest < 145);                                                           /* use_log cuts at 160 */
    return 0;
}
"""


class Logic(unittest.TestCase):
    def run_c(self, prog, src):
        with tempfile.TemporaryDirectory() as d:
            c = pathlib.Path(d) / "t.c"
            c.write_text(prog)
            subprocess.run(["cc", "-std=gnu11", "-Wall", "-Wextra", "-fsanitize=address,undefined", "-I", FW, c, FW / src, "-lm", "-o", d + "/t"], check=True)
            subprocess.run([d + "/t"], check=True)

    def test_touch_note(self):
        self.run_c(TOUCH, "touch_note_logic.c")

    def test_the_tool_reads_the_file(self):
        import puffs_force
        p = puffs_force.parse("press 3 1798000000 hard 520 ms, popped 1, fingers 1: ms size roll jolt\n0 5 0 12\n20 6 11 40\n"
                              "press 4 1798000003 light 60 ms, popped 0, fingers 1, a drag: ms size roll jolt\n0 5 0 1\n")
        self.assertEqual((p[0]["label"], p[0]["curve"][1], p[1]["drag"], len(p)), ("hard", (20, 6, 11, 40), True, 2))


APP = r"""#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "touch_sig.h"
enum { UI_POP_DOUBLE, UI_POP_HARD, UI_POP_CLICK, UI_POP_TICK, UI_POPS }; enum { UI_PRESS_OWN_HAPTIC = 0 };
static int POP, TRIED = -1, LIFTS, HALVES, KEEPS; static bool QUIET; int ui_micro_pop(void) { return POP; } void ui_micro_pop_try(int p) { POP = TRIED = p; } void ui_micro_pop_keep(void) { KEEPS++; } void ui_micro_pop_lift(void) { LIFTS++; } void ui_micro_pop_half(void) { HALVES++; } bool ui_micro_pop_quiet(void) { return QUIET; }
static char HEARD[64]; static int READY, STOPS, COVER, RUN; static bool CAN = true; static tsig_try_t TRY;
void tsig_stop(void) { STOPS++; } tsig_try_t tsig_trying(void) { return TRY; }
static bool go(int r) { if (CAN) { RUN = r; TRY = (tsig_try_t){ .state = TSIG_STARTING }; } return CAN; } bool tsig_try(void) { return go(2); } bool tsig_teach(void) { return go(1); }
static int avatar_rest_stage(void) { return COVER == 1; } static bool live_busy(void) { return COVER == 2; } static bool cam_alert_showing(void) { return COVER == 3; } static bool watch_active(void) { return COVER == 4; }
static int PMS, PRESTS, PNEAR; static float SIZE = 1; static unsigned PPOPS; static float press_force_practice(unsigned press, unsigned pops, int signal, int near, int ms, int rests, int dt) { if (!press) PPOPS = 0; if (pops > PPOPS) strcat(HEARD, "P"); PPOPS = pops; PMS = ms; PRESTS = rests; PNEAR = near; return press ? SIZE : 1; }
static void ui_press_add(lv_obj_t *o) {} static char LOG[400]; static void use_log(const char *f, ...) { va_list a; va_start(a, f); vsnprintf(LOG, sizeof LOG, f, a); va_end(a); }
typedef void (*gp_apply_cb)(void *, int32_t); typedef void (*gp_done_cb)(void *);
static void gp_spring(void *o, gp_apply_cb f, gp_done_cb d, float a, float b, float v, float r, float z) { f(o, (int32_t)b); if (d) d(o); } static void gp_spring_stop(void *o) {}
typedef int esp_err_t; typedef int nvs_handle_t; enum { ESP_OK, NVS_READONLY, NVS_READWRITE }; static uint8_t KEPT; static int WROTE;
static int nvs_open(const char *n, int m, nvs_handle_t *h) { *h = 1; return 0; } static void nvs_close(int h) {} static int nvs_commit(int h) { return 0; }
static int nvs_get_u8(int h, const char *k, uint8_t *v) { if (!KEPT) return 1; *v = KEPT; return 0; } static int nvs_set_u8(int h, const char *k, uint8_t v) { if (strlen(k) > 15) return 1; KEPT = v; WROTE++; return 0; }
@APP@
static void ticks(int n) { while (n--) tick(NULL); }
static const char *txt(lv_obj_t *l) { return lv_label_get_text(l); }
static bool buttons(void) { return !lv_obj_has_flag(s_mode[0], LV_OBJ_FLAG_HIDDEN) && !lv_obj_has_flag(s_mode[1], LV_OBJ_FLAG_HIDDEN); }
static void shoot(const char *dir, const char *name)
{
    if (!*dir) return;
    char p[300]; snprintf(p, sizeof p, "%s/%s.ppm", dir, name);
    lv_obj_update_layout(lv_screen_active());
    lv_draw_buf_t *b = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB888);
    FILE *f = fopen(p, "w"); fprintf(f, "P6 466 466 255\n");
    for (int y = 0; y < 466; y++) for (int x = 0; x < 466; x++) { uint8_t *q = b->data + y * b->header.stride + x * 3; int in = (x - 233) * (x - 233) + (y - 233) * (y - 233) < 233 * 233; uint8_t c[3] = { in ? q[2] : 60, in ? q[1] : 60, in ? q[0] : 60 }; fwrite(c, 1, 3, f); }
    fclose(f);
}
#define CHECK(c) do { if (!(c)) { printf("line %d: %s", __LINE__, #c); exit(0); } } while (0)
int main(int n, char **v)
{
    const char *dir = n > 1 ? v[1] : "";
    lv_init(); lv_display_t *d = lv_display_create(466, 466); static uint8_t buf[466 * 100 * 2] __attribute__((aligned(64))); lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_obj_t *p = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(p); lv_obj_set_size(p, 466, 466); lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    /* never taught: straight on Teach; the chip busy at first */
    CAN = false; forceapp_build(p); forceapp_shown(); ticks(3); CHECK(s_now_mode == FM_TEACH && !buttons() && !strcmp(txt(s_ask), "One moment")); CAN = true; ticks(2); CHECK(RUN == 1);
    TRY.state = TSIG_WAIT; tm_new(&TRY.asks); ticks(1); static const char KEYS[] = " PFNHTS";
    for (int k = 0; k < TM_ASKS; k++) {                                                        /* each says what, and where; asked again it's other words, never what was wrong */
        TRY.asks.n = k; TRY.state = TSIG_WAIT; TRY.why = TM_OK; ticks(1); int x, y; tm_place(&TRY.asks, &x, &y); char b[64], was[64]; snprintf(b, sizeof b, "%d of 40\nSwipe twice to stop", k + 1);
        lv_obj_update_layout(p); CHECK(*txt(s_ask) && !strcmp(txt(s_leave), b) && !*txt(s_count) && !*txt(s_hint) && !lv_obj_has_flag(s_dot, LV_OBJ_FLAG_HIDDEN) && lv_obj_get_x(s_dot) == x - DOT_D / 2 && lv_obj_get_y(s_dot) == y - DOT_D / 2);
        lv_point_t sz; lv_text_get_size(&sz, txt(s_ask), &inter_semibold_26, 0, 0, 330, 0); CHECK(sz.y < 2 * inter_semibold_26.line_height + 8 && 62 + sz.y < y - DOT_D / 2);   /* two lines, clear of the dot */
        lv_text_get_size(&sz, txt(s_leave), &inter_semibold_22, 0, 0, 400, 0); CHECK(sz.x < 224);
        snprintf(was, sizeof was, "%s", txt(s_ask)); if (k < 14) { snprintf(b, sizeof b, "teach-%d%c", k + 1, KEYS[tm_now(&TRY.asks)]); shoot(dir, b); }
        TRY.why = TM_AGAIN; ticks(1); CHECK(*txt(s_ask) && (tm_now(&TRY.asks) == TM_SLIDE) == !strcmp(txt(s_ask), was));
        lv_text_get_size(&sz, txt(s_ask), &inter_semibold_26, 0, 0, 330, 0); CHECK(sz.y < 2 * inter_semibold_26.line_height + 8);
        TRY.state = TSIG_ON; ticks(1); CHECK(lv_obj_get_style_bg_opa(s_dot, 0) == LV_OPA_COVER);
    }
    TRY.asks.n = 1; TRY.why = TM_OK; shoot(dir, "teach-on"); TRY.state = TSIG_LIFT; ticks(1); CHECK(!strcmp(txt(s_ask), "Lift your finger")); CHECK(!*HEARD);       /* it never buzzes */
    /* left part way: not taught */
    TRY.state = TSIG_DONE; ticks(1); CHECK(!WROTE && buttons() && lv_obj_has_flag(s_dot, LV_OBJ_FLAG_HIDDEN));
    lv_obj_send_event(s_mode[FM_TEACH], LV_EVENT_CLICKED, NULL); ticks(1); TRY.asks.n = TRY.asks.of = 40; ticks(1); CHECK(!WROTE); TRY.state = TSIG_DONE; TRY.total = 46; ticks(1);
    CHECK(!strcmp(txt(s_hint), "Saved. 46 presses in all") && !strcmp(txt(s_ask), "All done,\nthank you") && buttons() && KEPT == 1 && WROTE == 1); shoot(dir, "taught"); ticks(50); CHECK(WROTE == 1);
    KEPT = 1;
    /* opened again after a restart: Practice */
    forceapp_hidden(); s_taught = false; STOPS = 0; HEARD[0] = 0; forceapp_shown(); ticks(1); CHECK(s_now_mode == FM_PRACTICE && RUN == 2);
    TRY.state = TSIG_WAIT; ticks(1); CHECK(!strcmp(txt(s_ask), "Rest your finger,\nthen push") && !strcmp(txt(s_count), "0 popped\n0 didn't")); shoot(dir, "practice");
    TRY.press = 1; TRY.state = TSIG_ON; TRY.climb = 500; TRY.signal = 60; TRY.shift = 34; ticks(3); CHECK(!strcmp(txt(s_hint), "+6%   3 px") && s_fill == 2000 && !*HEARD && PNEAR == 500); shoot(dir, "practice-half");
    TRY.climb = 1000; TRY.pops = 1; ticks(1); CHECK(!strcmp(HEARD, "P") && s_fill == FULL); shoot(dir, "practice-pop"); ticks(40); CHECK(!strcmp(HEARD, "P"));
    /* the sign, and the push: the ring as large as the library says (press_force.c, its own test) */
    #define D lv_obj_get_style_width(s_part[0], 0)
    TRY.state = TSIG_ON; TRY.ms = 700; TRY.rests = 1; TRY.climb = 0; SIZE = 0.96f; ticks(1); CHECK(D == 161 && D == lv_obj_get_style_width(s_part[3], 0) && PMS == 700 && PRESTS == 1); shoot(dir, "practice-ready"); SIZE = 1; TRY.state = TSIG_WAIT; ticks(1); CHECK(D == RING_D && PMS == -1);
    TRY.state = TSIG_WAIT; TRY.press = 2; TRY.quiet = 1; ticks(1); CHECK(!strcmp(txt(s_count), "1 popped\n1 didn't") && !strcmp(txt(s_hint), "Missed one? Click or tap")); shoot(dir, "practice-after");
    TRY.marked = 1; ticks(1); CHECK(!strcmp(txt(s_hint), "Saved as a push")); TRY.marked = 0; TRY.popped = true; ticks(1); CHECK(!strcmp(txt(s_hint), "Not a push? Tap once")); TRY.marked = 2; ticks(1); CHECK(!strcmp(txt(s_hint), "Saved: not a push"));
    TRY.state = TSIG_DONE; ticks(1); CHECK(s_now_mode == FM_PICK && buttons() && !*txt(s_leave) && !*txt(s_count)); shoot(dir, "pick");
    lv_obj_send_event(s_mode[FM_PRACTICE], LV_EVENT_CLICKED, NULL); ticks(1); TRY.state = TSIG_FAILED; ticks(1); CHECK(!strcmp(txt(s_ask), "No signal") && buttons());
    for (COVER = 1; COVER <= 4; COVER++) { int c = COVER; COVER = 0; lv_obj_send_event(s_mode[c % 2], LV_EVENT_CLICKED, NULL); ticks(2); CHECK(s_asked); STOPS = 0; COVER = c; ticks(1); CHECK(s_now_mode == FM_PICK && STOPS == 1); }
    COVER = 0; lv_obj_send_event(s_mode[FM_PRACTICE], LV_EVENT_CLICKED, NULL); ticks(2);
    mode_set(FM_PICK); lv_obj_send_event(s_mode[FM_FEEL], LV_EVENT_CLICKED, NULL); ticks(3); CHECK(s_now_mode == FM_FEEL && !buttons() && !strcmp(txt(s_ask), "Tap to feel one.\nThe white one is used")); shoot(dir, "feel");
    for (int k = 0; k < UI_POPS; k++) { LIFTS = KEEPS = 0; CHECK(!lv_obj_has_flag(s_feel[k], LV_OBJ_FLAG_HIDDEN)); lv_obj_send_event(s_feel[k], LV_EVENT_PRESSED, NULL); CHECK(TRIED == k && !LIFTS); lv_obj_send_event(s_feel[k], LV_EVENT_RELEASED, NULL); CHECK(LIFTS == 1 && !KEEPS); } shoot(dir, "feel-tick");
    QUIET = true; mode_set(FM_FEEL); CHECK(!strcmp(txt(s_ask), "Quiet hours:\nnothing buzzes now")); QUIET = false;
    lv_obj_send_event(s_done, LV_EVENT_CLICKED, NULL); CHECK(KEEPS == 1 && buttons() && lv_obj_has_flag(s_feel[0], LV_OBJ_FLAG_HIDDEN));
    lv_obj_send_event(s_mode[FM_PRACTICE], LV_EVENT_CLICKED, NULL); ticks(2);
    STOPS = 0; forceapp_hidden(); CHECK(STOPS == 1 && !s_tick);
    KEPT = 9; forceapp_shown(); CHECK(s_now_mode == FM_TEACH);                               /* nonsense kept: as if never taught */
    /* closed: deleted and forgotten (nav.c apps_free), then built again as the first time */
    forceapp_hidden(); lv_obj_delete(s_panel); forceapp_freed(); CHECK(!s_ask && !s_part[0] && !s_mode[0]);
    KEPT = 1; { lv_obj_t *p = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(p); lv_obj_set_size(p, 466, 466); forceapp_build(p); } forceapp_shown(); ticks(1); CHECK(s_now_mode == FM_PRACTICE && D == RING_D);
    printf("ok");
    return 0;
}
"""


class App(unittest.TestCase):
    def test_the_whole_app(self):   # real LVGL, made-up signal. FORCE_PPM=folder writes the pictures
        if not H.available():
            self.skipTest("no LVGL here")
        src = "\n".join(x for x in (FW / "force_app.c").read_text().split("\n") if not x.startswith("#include") or "ui_gone.h" in x)
        out = H.run(APP.replace("@APP@", src), FW / "touch_sig_logic.c", FW / "inter_bold_28.c", *(FW / f"inter_semibold_{n}.c" for n in (22, 26)),
                    args=[os.environ["FORCE_PPM"]] if os.environ.get("FORCE_PPM") else [])
        self.assertEqual(out, "ok")


class Presence(unittest.TestCase):
    def test_in_the_build(self):
        cm, nav, app, note = read("CMakeLists.txt"), read("nav.c"), read("force_app.c"), read("touch_note.c")
        for f in ("touch_note.c", "touch_note_logic.c", "force_app.c"):
            self.assertIn(f'"{f}"', cm)
        self.assertIn("--wrap=esp_lcd_panel_io_rx_param", cm)
        self.assertIn('&icon_force, "Force")', nav)
        self.assertIn("case TILE_FORCE: app_open(&s_force); break;", nav)
        self.assertIn("forceapp_build, forceapp_shown, forceapp_hidden, ", nav)   # both ways a screen closes: test_app_panels
        self.assertIn("touch_note_read(down,", read("ui_fps.c"))
        self.assertIn("touch_note_woke();", read("main.c"))
        for w in ("TN_TAP", "TN_DRAG", "TN_ALMOST", "TN_HOLD"):
            self.assertIn(f"touch_note_home({w})", nav)
        self.assertIn('"force.log"', read("sync.c"))
        self.assertIn("if (tn_look(&s_t, now) && motion_accel_mg(mg)) tn_moved(&s_t, mg);", note)   # did the case move under the finger
        self.assertNotRegex(note, r"i2c|tx_param|_write")       # the glass is only read, and by its own driver
        # closed: nothing asks the chip, no timer
        hid = app[app.index("void forceapp_hidden(void)"):]
        for w in ("tsig_stop();", "lv_timer_delete(s_tick)"):
            self.assertIn(w, hid)
        btn, sig = read("buttons.c"), read("touch_sig.c")         # the lower button only marks while Teach runs, however it ends
        self.assertIn("marking = s_mark_on || (marking && pwr);", btn)
        self.assertIn("rest_raw = pwr && !marking;", btn)
        teach = sig[sig.index("static void teach_task("):sig.index("tsig_try_t tsig_trying(void)")]
        self.assertEqual((sig.count("buttons_mark(true)"), sig.count("buttons_mark(false)"), sig.count("motion_six_on(false)")), (1, 1, 1))
        end = teach[teach.rindex("if (b->six == SIX_RUN)"):]
        for w in ("motion_six_on(false);", "heap_caps_free(maps);"):
            self.assertIn(w, end)
        self.assertNotIn("return", teach)                         # one way out
        self.assertEqual(read("sync.c").count('"teach.log"'), 2)
        for gone in ("Signal test", "Try it\"", "tsig_test", "xTaskCreate", '"motion.h"', "motion_", "haptic_play"):   # 29 Dec: Teach and Practice, on the signal alone
            self.assertNotIn(gone, app)
        self.assertNotIn("force_logic", cm)
        self.assertNotIn("haptic_stop", app)                    # nothing here cuts a buzz short (29 Dec: the let-go's cut the pop's)
        self.assertEqual(app.count("press_force_practice(n.press"), 1)   # the buzzes and the motion: as everywhere

    def test_one_report_is_the_drivers(self):   # the driver still reads 10 bytes with no register: else the record is blind
        drv = ROOT / "firmware" / "managed_components" / "waveshare__esp_lcd_touch_cst9217" / "esp_lcd_touch_cst9217.c"
        if not drv.exists():
            self.skipTest("no managed components here")
        s = drv.read_text()
        for w in ("CST9217_MAX_TOUCH_POINTS 1\n", "CST9217_DATA_LENGTH (CST9217_MAX_TOUCH_POINTS * 5 + 5)"):
            self.assertTrue(w in s, w)
        self.assertTrue(re.search(r"esp_lcd_panel_io_rx_param\([^,]*, -1,", s))


if __name__ == "__main__":
    unittest.main()
