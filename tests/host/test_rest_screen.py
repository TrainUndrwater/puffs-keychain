"""The rest screen (29 Dec): after a minute idle only home's own clock stays, dim, where it always is. On
battery it's fully off 10 minutes later (3 at night); on the charger the time stays. No Z's, no green dot.
rest_logic.h is compiled and run; main.c's own rest functions are run against a pretend panel and clock."""
import pathlib
import re
import subprocess
import tempfile
import unittest

import lvgl_host
from datetime import datetime
from zoneinfo import ZoneInfo
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
MAIN = (FW / "main.c").read_text()
AV = (FW / "avatar.c").read_text()
FACE = (FW / "voicechat_face.c").read_text()


def body(src, sig):
    b = src[src.index(sig):]
    return b[:b.index("\n}\n") + 3]


def cc(code):
    d = Path(tempfile.mkdtemp())
    (d / "t.c").write_text(code)
    subprocess.run(["cc", "-w", "-I", str(FW), "-o", str(d / "t"), str(d / "t.c")], check=True)
    return lambda *a: subprocess.run([str(d / "t"), *map(str, a)], capture_output=True, text=True, check=True, timeout=20).stdout


STUBS = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <time.h>
#include "rest_logic.h"
#define TAG ""
#define ESP_LOGI(...)
#define ESP_OK 0
#define CONFIG_PUFFS_SCREEN_TIMEOUT_SEC 60
#define STAGE(x)
typedef struct { int on; } lv_timer_t;
static int64_t T = 1000000; static int64_t now_ms(void) { return T; }
static int night, clock_ok = 1, panel = 100, asleep, stage, drawn, pct_max, slider = 70, home, playing, chat, clip, late;
static lv_timer_t tm1; static void (*tcb)(lv_timer_t *);
static lv_timer_t *lv_timer_create(void (*cb)(lv_timer_t *), int ms, void *u) { tcb = cb; return &tm1; }
static void lv_timer_delete(lv_timer_t *t) { tcb = 0; }
static int level = 255; static void board_display_level(int l) { level = l; panel = (l * 100 + 254) / 255; if (panel > pct_max) pct_max = panel; }
static void bsp_display_unlock(void) {}
static bool screen_lock(const char *w) { return true; }
static void board_display_sleep(void) { asleep = 1; }
static void board_display_unsleep(void) { asleep = 0; }
static void board_display_idle(bool b) {} static void avatar_set_low_color(bool b) {}
static int nav_brightness(void) { return slider; }
static bool vcface_clock_ready(void) { return clock_ok; }
static bool vcface_rest_drawn(void) { return drawn; }
static int avatar_rest_stage(void) { return stage; }
static void fade_none(void); static void avatar_rest(int s) { stage = s; if (s) fade_none(); if (s == 1) drawn = 0; }
static struct { int battery_mv; } pw = { 3900 }; static typeof(pw) power_read(void) { return pw; }
static void watch_rest_close(void) {} static bool live_busy(void) { return false; } static bool draw_busy(void) { return false; }
static bool camplay_holds_awake(void) { return clip; } static int dozes; static bool music_doze(void) { dozes++; return playing; }
static bool nav_chat_open(void) { return chat; } static void nav_home(void) { home++; }
static void lv_obj_invalidate(void *o) {} static void *lv_screen_active(void) { return 0; } static void touch_note_woke(void) {}
static void batlog(const char *l) { printf("[%s]", l); }
static int64_t remote, owner, s_woke_at; static int64_t use_log_test_ms(void) { return remote; } static int64_t owner_last_ms(const char **w) { return owner; }
static void pwrsleep_light(bool on);
static void nav_bright_wake(void) {} static void nav_bright_rest(bool used) {}
static bool s_just_woke, s_panel_off; static int64_t s_black_at, s_last_activity, s_rest_req, s_time_at, s_cam_off_activity = INT64_MIN, s_cam_time_at; static int s_cam_from; static bool s_cam_hello, used_since_boot;
#define CAM_ALERT_MS 30000
#define NO_CAM INT64_MIN
static bool app_screen_fading(void); static int moving, light, light_offs; static bool nav_still(void) { return !moving; }
static int s_panel = 255; static bool s_on_battery, s_power_known = true;
static enum { SCREEN_AWAKE, SCREEN_DOZING, SCREEN_OFF } s_screen;
#define REST_BLACK_MS 1000
typedef struct { double lat, lon; bool ok; } wx_place_t; static int placed = 1, s_hour = 12;   // noon in London; "dark": 2 AM there
static bool live_kit_place(wx_place_t *p) { *p = (wx_place_t){ 51.5, -0.1, placed }; return placed; }
static time_t clk(time_t *t) { return 1798632000 + (s_hour - 12) * 3600 + T / 1000 - 1000; }
#define time clk
static bool rest_dark(void) { return night; }
#include "rest_fade.h"
static int in_app, inactive = 1 << 20, fades; static rest_fade_t pic;
static bool nav_home_settled(void) { return !in_app; } static bool watch_active(void) { return false; }
static void ui_meas_begin(const char *n) { fades++; }
typedef struct { int frames, draw_ms; } ui_meas_took_t; static bool ui_meas_take(const char *n, ui_meas_took_t *o) { *o = (ui_meas_took_t){ 15, 135 }; return true; }
#define use_log(...) (printf("["), printf(__VA_ARGS__), printf("] "))
static int lv_display_get_inactive_time(void *d) { return inactive; }
typedef int lv_event_t; static void (*strip)(lv_event_t *); static void *lv_display_get_default(void) { return 0; }
#define lv_display_add_event_cb(d, f, c, u) (strip = f)
static void avatar_rest_fade(rest_fade_t f) { pic = f; }
static void fade_none(void) { pic = (rest_fade_t){ 0 }; }
static void pwrsleep_light(bool on) { if (light && !on) light_offs++; light = on; }
typedef int nvs_handle_t, esp_err_t; enum { NVS_READONLY, NVS_READWRITE, LV_RESULT_OK };
static int kept[3], commits;   // what flash holds: day, night, the slider's
static int *key(const char *k) { return !strcmp(k, "rest_day") ? &kept[0] : !strcmp(k, "rest_night") ? &kept[1] : &kept[2]; }
static int nvs_open(const char *n, int m, int *h) { return 0; } static void nvs_close(int h) {} static int nvs_commit(int h) { commits++; return 0; }
static int nvs_get_u8(int h, const char *k, uint8_t *v) { if (!*key(k)) return 1; *v = *key(k); return 0; }
static int nvs_set_u8(int h, const char *k, uint8_t v) { *key(k) = v; return 0; }
static void (*later)(void *); static int lv_async_call(void (*f)(void *), void *u) { later = f; return LV_RESULT_OK; }
static void pwrsleep_light_poke(void) {}
static bool first_room_due(void) { return false; } static void first_room_save(void) {}   // (test_first_room.py)
''' + re.sub(r'#include "[^\n]*\n', "", (FW / "rest_level.c").read_text().replace("save(void", "rl_save(void").replace("rest_level_rl_save", "rest_level_save").replace("call(save,", "call(rl_save,"))


def rest_main():
    a = MAIN.index("static void panel_power_on(void)")
    b = MAIN.index("// After you let go of BOOT the pal works")
    c = MAIN.index("static void screen_doze(void)   // home's clock alone")
    d = MAIN.index("// ------------------------------------------------------------- battery.log")
    only = [l for l in MAIN.splitlines() if l.startswith("bool app_alert_only(void)")][0] + "\n"
    k = MAIN.index("{", MAIN.index("case EV_CAMERA_WAKE:   // a camera alert wakes the screen"))
    k = MAIN[k:MAIN.index("s_cam_from = from;", k)] + "s_cam_from = from; }"
    return only + MAIN[a:b] + MAIN[c:d] + "static void camera(void)\n" + k + "\n"


RUN = STUBS + rest_main() + r'''
static void show(void) { printf(" %s%s%d\n", s_screen == SCREEN_AWAKE ? "awake" : s_screen == SCREEN_DOZING ? "time" : "off", asleep ? "/panel off " : " ", panel); }
static void turn(int ms) { for (int k = 0; k < ms; k += 10) { T += 10; inactive += 10; if (tcb) tcb(&tm1); if (later && !light) { void (*f)(void *) = later; later = 0; f(0); } } }
static void pass(int s) { for (int i = 0; i < s * 10; i++) { turn(100); screen_maybe_sleep(false); rest_tick(); } }
static void ramp(void) { for (int i = 0; i < 40 && tcb; i++) { T += 10; if (i == 2) drawn = 1; tcb(&tm1); } }
int main(int c, char **v)
{
    s_last_activity = T;
    for (int i = 1; i < c; i++) {
        char *a = v[i];
        if (!strcmp(a, "batt")) s_on_battery = true;
        else if (!strcmp(a, "usb")) s_on_battery = false;
        else if (!strcmp(a, "night")) { night = 1; s_hour = 2; }
        else if (!strcmp(a, "dark")) s_hour = 2;
        else if (!strcmp(a, "15:55")) s_hour = 15, T += 55 * 60000, s_last_activity = T;
        else if (!strcmp(a, "noplace")) placed = 0;
        else if (!strcmp(a, "noclock")) clock_ok = 0;
        else if (!strcmp(a, "clock")) clock_ok = 1;
        else if (!strcmp(a, "rest")) { s_last_activity = T; s_rest_req = T; }
        else if (!strcmp(a, "plug")) { s_on_battery = false; if (s_screen == SCREEN_OFF) screen_doze(); else if (s_screen == SCREEN_AWAKE) screen_wake(); }
        else if (!strcmp(a, "remote")) { screen_wake(); ramp(); remote = T; }
        else if (!strcmp(a, "touch")) { screen_wake(); ramp(); owner = T; }
        else if (!strcmp(a, "darkboot")) { s_screen = SCREEN_OFF; stage = 0; }
        else if (!strcmp(a, "unplug")) { s_on_battery = true; if (s_screen == SCREEN_DOZING) s_time_at = now_ms(); else screen_wake(); }
        else if (!strcmp(a, "wake")) { pct_max = 0; screen_wake(); ramp(); printf("(max %d, stage %d)", pct_max, stage); }
        else if (!strcmp(a, "camera")) { camera(); ramp(); }
        else if (!strncmp(a, "sleepbright ", 12)) printf("(%s)", rest_level_cmd(a + 12) ? "ok" : "no");
        else if (!strncmp(a, "slider ", 7)) slider = atoi(a + 7);
        else if (!strncmp(a, "ms ", 3)) { turn(atoi(a + 3)); rest_tick(); printf("(%d)", level); }
        else if (!strcmp(a, "light")) light = 1;
        else if (!strcmp(a, "move")) moving = 1;
        else if (!strcmp(a, "still")) moving = 0;
        else if (!strcmp(a, "restart")) { s_pct[1] = REST_DAY_PCT; s_pct[0] = REST_NIGHT_PCT; rest_level_load(); }
        else if (!strcmp(a, "flash")) printf("(day %d night %d slider %d, %d writes, light off %d, woke %lld)", kept[0], kept[1], kept[2], commits, light_offs, (long long)s_woke_at);
        else if (!strcmp(a, "dozes")) printf("(dozes %d)", dozes);
        else pass(atoi(a));
    }
    show();
}
'''


class Stages(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.run_ = staticmethod(cc(RUN))

    def go(self, *a):
        return self.run_(*a).strip()

    def end(self, *a):
        return self.go(*a).split("]")[-1].strip()

    def test_a_camera_alert_leaves_it_as_it_was(self):   # 30 Dec: it always ended on the time
        self.assertEqual(self.end("batt", 62, 601, 5, "camera", 40), "off/panel off 0")
        self.assertEqual(self.end("batt", 62, 601, 5, "camera", 20, "camera", 40), "off/panel off 0")   # a second over the first
        self.assertEqual(self.end("batt", 62, 601, 5, "camera", 10, "touch", 62), "time 15")             # someone was there
        self.assertEqual(self.end("batt", "darkboot", 15, "camera", 40), "off/panel off 0")              # soon after a start (its times go below 0)
        self.assertIn("(dozes 0)", self.go("batt", "darkboot", 15, "camera", 40, "dozes"))
        self.assertEqual(self.end("batt", 62, 300, "camera", 40), "time 15")
        self.assertEqual(self.end("batt", 62, 300, "camera", 310), "off/panel off 0")                   # the time's own wait went on
        self.assertEqual(self.end("batt", 62, 300, "camera", 40, 200), "time 15")
        self.assertEqual(self.end("usb", 62, "camera", 40), "time 15")
        # nothing under it is opened or sent home: once for the first rest, not again
        self.assertIn("(dozes 1)", self.go("batt", 62, 601, 5, "camera", 40, "dozes"))
        self.assertIn("(dozes 2)", self.go("batt", 62, 601, 5, "camera", 10, "touch", 62, "dozes"))

    def test_the_camera_wakes_it_in_its_own_case(self):
        first = MAIN[MAIN.index("switch (ev.type) {\n            case EV_REC_STARTED"):][:700]
        self.assertLess(first.index("case EV_CAMERA_WAKE:"), first.index("default:"))   # the general wake hid that it was off
        i = MAIN.index("if (s_just_woke && app_alert_only())")
        self.assertLess(i, MAIN.index("overlay = MOOD_WAKE;"))
        self.assertIn("!app_alert_only() && !cam_alert_showing()) {", MAIN[i:i + 400])
        mus = (pathlib.Path(__file__).resolve().parents[2] / "firmware/main/music.c").read_text()
        self.assertLess(mus.index("if (!s_open && (app_alert_only() || cam_alert_showing() || !nav_still())) {"), mus.index("} else if (s_want_open || (home"))

    def test_day_and_night_level(self):   # 30 Dec: 7% sunrise to sunset, 5% at night
        self.assertEqual(self.end("usb", "dark", 62), "time 5")
        self.assertEqual(self.end("usb", "noplace", 62), "time 5")
        self.assertEqual(self.end("usb", "15:55", 62), "time 15")                       # sunset there: 15:58
        self.assertEqual(self.end("usb", "15:55", 420), "time 5")                      # over it while it rests: by itself
        self.assertEqual(self.go("usb", "15:55", 420).count("rest: sun up"), 1)

    def test_after_our_own_step_straight_to_off(self):   # 30 Dec: only on battery, only if nobody touched it since
        self.assertEqual(self.end("batt", 662, "remote", 14), "awake 70")
        self.assertTrue(self.end("batt", 662, "remote", 18).startswith("off/panel off"))
        self.assertIn("only a remote step", self.go("batt", 662, "remote", 18))
        self.assertEqual(self.end("batt", 662, "remote", 10, "remote", 10), "awake 70")   # between two steps
        self.assertEqual(self.end("batt", 662, "remote", 5, "touch", 62), "time 15")
        self.assertEqual(self.end("batt", 662, "touch", 5, "remote", 62), "time 15")      # someone was using it
        self.assertEqual(self.end("usb", 62, "remote", 62), "time 15")                    # on the charger: the time

    def test_started_dark(self):   # an update that came while it rested
        self.assertTrue(self.end("batt", "darkboot", 3).startswith("off/panel off"))
        self.assertEqual(self.end("usb", "darkboot", 3), "time 15")

    def test_battery_by_day(self):
        self.assertEqual(self.end("batt", 59), "awake 100")
        self.assertEqual(self.end("batt", 62), "time 15")
        self.assertEqual(self.end("batt", 655), "time 15")
        self.assertEqual(self.end("batt", 665), "off/panel off 0")

    def test_battery_at_night(self):
        self.assertEqual(self.end("batt", "night", 235), "time 5")
        self.assertEqual(self.end("batt", "night", 245), "off/panel off 0")

    def test_on_the_charger_the_time_stays(self):
        self.assertEqual(self.end("usb", 7200), "time 15")
        self.assertEqual(self.end("usb", "night", 7200), "time 5")

    def test_rest_button(self):
        self.assertEqual(self.end("batt", "rest", 2), "time 15")   # a second's fade first
        self.assertEqual(self.end("batt", "rest", 598), "time 15")
        self.assertEqual(self.end("batt", "rest", 603), "off/panel off 0")
        self.assertEqual(self.end("usb", "rest", 7200), "time 15")

    def test_plug_and_unplug(self):
        self.assertEqual(self.end("batt", 700, "plug"), "time 15")
        self.assertEqual(self.end("batt", 700, "plug", 3000), "time 15")
        self.assertEqual(self.end("usb", 3000, "unplug", 595), "time 15")     # its wait starts at the unplug
        self.assertEqual(self.end("usb", 3000, "unplug", 605), "off/panel off 0")
        self.assertEqual(self.end("batt", 100, "plug", 3000), "time 15")

    def test_no_clock_straight_to_off(self):
        self.assertEqual(self.end("batt", "noclock", 65), "off/panel off 0")
        self.assertEqual(self.end("usb", "noclock", 65), "off/panel off 0")
        self.assertEqual(self.end("usb", "noclock", 65, "clock", 1), "time 15")   # on the charger, once there is one

    def test_wake_goes_up_to_the_slider_and_never_over(self):
        for rests in (62, 700):
            out = self.go("batt", rests, "wake")
            self.assertIn("(max 70, stage 0)", out)
            self.assertTrue(out.endswith("awake 70"), out)

    def test_camera_from_off_and_back_to_off(self):
        out = self.go("batt", 700, "camera", 30)
        self.assertTrue(out.endswith("awake 70"), out)
        out = self.go("batt", 700, "camera", 37)
        self.assertTrue(out.endswith("off/panel off 0"), out)
        self.assertEqual(out.count("[rest: time]"), 1)         # not by way of the time
        self.assertIn("[rest: off, as before the camera]", out)
        self.assertTrue(self.go("batt", 62, "camera", 37).endswith("time 15"))   # from the time: back to it


class Sun(unittest.TestCase):
    """Day is sunrise to sunset, from the time and the place alone. Times: public tables."""
    @classmethod
    def setUpClass(cls):
        cls.f = staticmethod(cc(r'''#include <stdio.h>
#include <stdlib.h>
#include "rest_logic.h"
int main(int c, char **v) { double la = atof(v[1]), lo = atof(v[2]); int64_t t = atoll(v[3]), u, d; bool ok = rest_sun_times(la, lo, t, &u, &d);
    printf("%d %lld %lld %d %d %d %d %d %d", ok, (long long)u, (long long)d, rest_by_day(true, la, lo, u - 60), rest_by_day(true, la, lo, u + 60), rest_by_day(true, la, lo, d - 60), rest_by_day(true, la, lo, d + 60),
           rest_by_day(true, la, lo, t), rest_by_day(false, la, lo, t)); }'''))

    def at(self, lat, lon, zone, *day):
        z = ZoneInfo(zone)
        r = [int(x) for x in self.f(lat, lon, int(datetime(*day, tzinfo=z).timestamp())).split()]
        return r, [datetime.fromtimestamp(x, z) for x in r[1:3]]

    def test_the_two_times(self):
        for lat, lon, zone, day, up, down in ((39.74, -104.99, "America/Denver", (2026, 12, 30, 12), "7:21", "16:45"), (39.74, -104.99, "America/Denver", (2026, 6, 21, 12), "5:33", "20:32"),
                                              (51.5, -0.13, "Europe/London", (2026, 6, 21, 12), "4:43", "21:21"), (-33.87, 151.21, "Australia/Sydney", (2026, 12, 21, 12), "5:41", "20:05")):
            r, got = self.at(lat, lon, zone, *day)
            for g, want in zip(got, (up, down)):
                h, m = map(int, want.split(":"))
                self.assertLessEqual(abs(g.hour * 60 + g.minute - h * 60 - m), 3, (zone, day, want, g))
                self.assertEqual(g.date().day, day[2])
            self.assertEqual(r[3:], [0, 1, 1, 0, 1, 0])                                # a minute before and after both; no place: night

    def test_midnight_summer_time_and_no_clock(self):
        S = (39.74, -104.99, "America/Denver")
        for h, day in ((0, 0), (3, 0), (6, 0), (9, 1), (12, 1), (16, 1), (18, 0), (23, 0)):
            self.assertEqual(self.at(*S, 2026, 12, 30, h)[0][7], day, h)
        a, b = self.at(*S, 2026, 3, 7, 12)[1], self.at(*S, 2026, 3, 8, 12)[1]           # the clocks go forward that night
        self.assertEqual([(y.hour - x.hour) in (0, 1) for x, y in zip(a, b)], [True, True])
        self.assertLess(abs((b[0].timestamp() - a[0].timestamp()) - 86400), 200)
        self.assertEqual(self.f(39.74, -104.99, 100000).split()[7], "0")               # no clock yet
        self.assertEqual(self.at(69.6, 18.9, "Europe/Oslo", 2026, 12, 21, 12)[0][0], 0)  # no sun at all that day, and no loop
        self.assertEqual(self.at(69.6, 18.9, "Europe/Oslo", 2026, 6, 21, 12)[0][0], 0)


class Logic(unittest.TestCase):
    def test_numbers(self):
        out = cc(r'''#include <stdio.h>
#include "rest_logic.h"
int main(void) {
    for (int ms = 0; ms <= 220; ms += 20) printf("%d ", rest_ramp_pct(REST_DAY_PCT, 70, ms));
    printf("| %d | ", rest_ramp_pct(8, 5, 100));
    for (int n = 0; n < 20; n++) { int x, y; rest_shift(n, &x, &y); printf("%d,%d ", x, y); } }''')()
        up, down, at = out.split("|")
        up = [int(x) for x in up.split()]
        self.assertEqual((up[0], up[10], up[11]), (15, 70, 70))
        self.assertEqual(up, sorted(up))
        self.assertGreaterEqual(up[0] * 255 // 100, 10)      # what the panel gets, of 255: still a level of its own, not off (30 Dec: 20 -> 12)
        self.assertIn(int(down), (6, 7))
        at = [tuple(map(int, p.split(","))) for p in at.split()]
        self.assertEqual(at[0], (0, 0))
        self.assertEqual(len(set(at)), 9)
        for (a, b), (c, d) in zip(at, at[1:]):
            self.assertLessEqual(max(abs(a), abs(b), abs(a - c), abs(b - d)), 3)
            self.assertNotEqual((a, b), (c, d))

    def test_the_night(self):   # 10:30 PM to 7 AM on battery, with a clock (21 Dec)
        src = MAIN[MAIN.index("#define DARK_FROM_MIN"):MAIN.index("static bool rest_dark(void)")]
        out = cc("#include <stdbool.h>\n#include <stdio.h>\n" + src + """int main(void) {
    int t[][4] = {{1,1,22,29},{1,1,22,30},{1,1,23,59},{1,1,0,0},{1,1,6,59},{1,1,7,0},{1,1,12,0},{1,1,21,30},{0,1,23,0},{1,0,23,0}};
    for (int i = 0; i < 10; i++) putchar('0' + rest_dark_at(t[i][0], t[i][1], t[i][2], t[i][3]));
}""")()
        self.assertEqual(out, "0111100000")


CLOCK = r'''
#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include "rest_logic.h"
typedef struct { int x, y, w, h, hidden; } lv_obj_t;
typedef struct { int ready; } lv_timer_t; typedef int lv_event_t; typedef int lv_layer_t; typedef int lv_area_t;
#define LV_OBJ_FLAG_HIDDEN 1
#define LV_OBJ_FLAG_CLICKABLE 2
#define LV_OBJ_FLAG_SCROLLABLE 4
#define LV_EVENT_DRAW_MAIN 0
#define CLOCK_Y 33
static int inval; static lv_obj_t face, pool[4]; static lv_timer_t ct;
static lv_obj_t *s_face = &face; static lv_timer_t *s_clock_t = &ct; static unsigned char px[1], *s_cbuf = px;
static int s_cw = 300, s_ch = 120, s_shown_min = 5;
static bool lv_obj_has_flag(lv_obj_t *o, int f) { return o->hidden; }
static lv_obj_t *lv_obj_create(lv_obj_t *p) { return &pool[0]; } static void lv_obj_delete(lv_obj_t *o) {}
static void lv_obj_remove_style_all(lv_obj_t *o) {} static void lv_obj_remove_flag(lv_obj_t *o, int f) {}
static void lv_obj_add_event_cb(lv_obj_t *o, void (*f)(lv_event_t *), int e, void *u) {}
static void lv_obj_set_size(lv_obj_t *o, int w, int h) { o->w = w; o->h = h; } static void lv_obj_set_pos(lv_obj_t *o, int x, int y) { o->x = x; o->y = y; }
static void lv_obj_invalidate(lv_obj_t *o) { inval++; } static void lv_timer_ready(lv_timer_t *t) { t->ready++; }
static void rest_draw_cb(lv_event_t *e) {}
static lv_obj_t *s_rest_clock; static int s_rest_n; static bool s_rest_drawn;
'''


class TheClock(unittest.TestCase):
    def test_same_place_then_a_nudge_a_minute(self):
        a = FACE.index("static void rest_place(void)   // the picture")
        b = FACE.index("bool vcface_rest_drawn(void)")
        out = cc(CLOCK + FACE[a:b] + r'''
int main(void) {
    lv_obj_t cover = { 0 };
    vcface_rest(&cover); rest_place();                       // made again as it comes (from off): not a move yet
    printf("%d,%d ", s_rest_clock->x, s_rest_clock->y);
    s_rest_drawn = true; inval = 0;
    for (int m = 0; m < 9; m++) { rest_place(); printf("%d,%d ", s_rest_clock->x, s_rest_clock->y); }
    printf("| %d ", inval);
    vcface_rest(0); printf("%d ", s_rest_clock == 0); rest_place();
}''')()
        at, rest = out.split("|")
        at = [tuple(map(int, p.split(","))) for p in at.split()]
        home = ((466 - 300) // 2, 33)
        self.assertEqual(at[0], home)
        self.assertEqual(at[9], home)
        self.assertNotEqual(at[1], home)
        self.assertEqual(rest.split(), ["9", "1"])             # one redraw a minute, and gone after

    def test_home_puts_it_in_the_same_place(self):
        b = body(FACE, "static void clock_box(void)")
        self.assertIn("lv_obj_set_pos(s_clock, (466 - s_cw) / 2, CLOCK_Y);", b)
        self.assertIn("(466 - s_cw) / 2 + dx, CLOCK_Y + dy", body(FACE, "static void rest_place(void)   // the"))

    def test_only_the_minute_draws_it_and_nothing_while_off(self):
        self.assertIn("rest_place();", body(FACE, "static bool clock_bake(void)"))
        cb = body(FACE, "static void clock_cb(lv_timer_t *t)")
        self.assertIn("if (avatar_rest_stage() == 3) { s_shown_min = -1;", cb)
        self.assertIn("(uint32_t)(60 - tm.tm_sec) * 1000 + 50", cb)
        self.assertIn("if (!s_cbuf || s_shown_min < 0) return;", body(FACE, "static void rest_draw_cb(lv_event_t *e)"))   # never an old time


SCREEN = r"""
#include "lvgl.h"
#include "src/core/lv_obj_private.h"
#include <stdio.h>
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"
#include <string.h>
#include "rest_fade.h"
static lv_obj_t *s_scr, *s_rest;
static int s_rest_stage, drawn;
static bool ui_layer_drain(lv_layer_t *l, const char *w) { while (l->draw_task_head) { lv_draw_dispatch_wait_for_request(); lv_draw_dispatch(); } return true; }
static lv_obj_t *s_sprite; static lv_obj_t *vcface_obj(void) { return NULL; } static void vcface_dim(int b) {}
static void vcface_rest(lv_obj_t *o) { (void)o; }
static void pal_cover_apply(void) {}
%s
static uint32_t ms;
static uint32_t tick(void) { return ms; }
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { (void)a; (void)p; lv_display_flush_ready(d); }
static void draw(lv_event_t *e) { (void)e; drawn++; }
static int second(void) { int was = drawn; for (int i = 0; i < 100; i++) { ms += 10; lv_timer_handler(); } return drawn - was; }
int main(void)
{
    static uint8_t buf[466 * 466 * 2];
    lv_init();
    lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(466, 466);
    lv_display_set_flush_cb(d, flush);
    lv_display_set_buffers(d, buf, NULL, sizeof(buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    s_scr = lv_screen_active();
    lv_obj_t *app = lv_obj_create(s_scr), *l = lv_label_create(app);   // an app with a title that scrolls round
    lv_obj_set_size(app, 466, 466);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_width(l, 100);
    lv_label_set_text(l, "A long title that doesn't fit in its place");
    lv_obj_add_event_cb(l, draw, LV_EVENT_DRAW_MAIN, NULL);
    printf("%%d", second());
    for (int k = 0; k < 2; k++) {
        avatar_rest(1); second(); printf(" %%d", second());
        avatar_rest(3); printf(" %%d", second());
        avatar_rest(0); printf(" %%d", second());
    }
    return 0;
}
"""


class NothingUnderTheClock(unittest.TestCase):   # 30 Dec: Music's title scrolled, unseen, all the time the clock showed
    @unittest.skipUnless(lvgl_host.available(), "no LVGL here")
    def test_it_isnt_drawn_and_comes_back(self):
        awake, *rest = map(int, lvgl_host.run(SCREEN % AV[AV.index("static bool s_alone;"):AV.index("\n}\n", AV.index("void avatar_rest(int stage)")) + 3]).split())
        self.assertGreater(awake, 20)
        for clock, off, back in (rest[:3], rest[3:]):
            self.assertEqual((clock, off), (0, 0))
            self.assertGreater(back, 20)


class Wired(unittest.TestCase):
    def test_the_cover(self):
        r = body(AV, "void avatar_rest(int stage)")
        self.assertIn("lv_layer_top()", r)                     # over the status strip and the badge
        self.assertIn("lv_obj_move_foreground(s_rest)", r)
        self.assertIn("    vcface_rest(stage == 1 ? s_rest : NULL);\n    pal_cover_apply();", r)
        self.assertIn("bool off = s_covered || s_rest_stage;\n    sprites_hold(128, off);", AV)

    def test_no_zs_no_dot(self):
        for f in ("avatar.c", "main.c", "icons_inflate.c", "icons_z.c", "CMakeLists.txt"):
            t = (FW / f).read_text()
            for gone in ("zzz_use", "big_z", "iz_zzz", "s_sleep_z", "REST_DOT", "s_rest_dot", "REST_ONLY", "zzz.c"):
                self.assertNotIn(gone, t, f)
        self.assertFalse((FW / "zzz.c").exists())

    def test_the_panel(self):
        self.assertNotIn("bsp_display_backlight_on", body(MAIN, "static void screen_wake(void)"))   # that's 100 %
        w = body(MAIN, "static void screen_wake(void)")
        self.assertLess(w.index("panel_power_on();"), w.index("ramp_start("))
        z = body(MAIN, "static void screen_doze(void)   // home's")
        self.assertLess(z.index("panel_power_on();"), z.index("avatar_rest(1);"))
        self.assertIn("!(avatar_rest_stage() == 3 && !s_panel_off) &&", MAIN)       # no nap before it's off
        self.assertIn("        rest_tick();", MAIN)
        b = body((FW / "board.c").read_text(), "void board_display_unsleep(void)")
        self.assertLess(b.index("0x11u"), b.index("pdMS_TO_TICKS(120)"))
        self.assertLess(b.index("pdMS_TO_TICKS(120)"), b.index("0x29u"))

    def test_power_and_button_edges(self):
        self.assertIn("if (!on_battery && s_screen == SCREEN_OFF) screen_doze();\n"
                      "                else if (on_battery && s_screen == SCREEN_DOZING) s_time_at = now_ms();\n"
                      "                else screen_wake();", MAIN)
        self.assertIn("if (on_battery && MILESTONE >= 1 && talk == TALK_IDLE &&", MAIN)   # no deep sleep on the charger
        c = MAIN[MAIN.index("case EV_BTN_PWR:"):]
        c = c[:c.index("break;")]
        self.assertIn("if (!woke_screen && now_ms() > 6000) {", c)   # a press that woke it only wakes it
        self.assertIn("s_rest_req = now_ms();", c)
        for case in ("case EV_BTN_NOTE:", "case EV_TOUCH:"):
            self.assertIn("s_rest_req = 0;", MAIN[MAIN.index(case):][:120])
        self.assertIn("{ PIN_BOOT, PIN_TOUCH, PIN_IMU }", (FW / "pwrsleep.c").read_text())   # what wakes it: untouched

    def test_wifi_and_cameras_as_before(self):   # the time: the Z's rules; off: the dot's
        self.assertIn("s_screen == SCREEN_DOZING ? CAM_STAGE_ZZZ : CAM_STAGE_DOT;", MAIN)
        self.assertIn("if (!on_battery || stage == CAM_STAGE_AWAKE) return CAM_WIFI_ON;", (FW / "cam_alert_logic.c").read_text())


if __name__ == "__main__":
    unittest.main()
