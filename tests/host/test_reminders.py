"""Reminders and timers kept on Puffs (31 Dec): the real remind_logic.c and remind.c on a made-up clock, card, list of alerts and
talk. Made-up reminders; no device, no network."""
import calendar
import ctypes
import datetime as dt
import json
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest
import zoneinfo

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware/main"
LA = zoneinfo.ZoneInfo("America/Los_Angeles")
read = lambda f: (FW / f).read_text()  # noqa: E731

SHIM = r"""
#include <errno.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "live_tools_logic.h"
#include "remind.h"
#include "remind_logic.h"
#define EXT_RAM_BSS_ATTR
#define MALLOC_CAP_SPIRAM 0
#define heap_caps_malloc(n, c) malloc(n)
#define heap_caps_free free
#define pdMS_TO_TICKS(x) (x)
#define portMAX_DELAY -1
#define pdTRUE 1
#define EV_REMIND 77
typedef int *SemaphoreHandle_t;
static int lock_; static SemaphoreHandle_t xSemaphoreCreateMutex(void) { lock_ = 0; return &lock_; }
static int xSemaphoreTake(int *l, int w) { if (*l) { if (w) abort(); return 0; } *l = 1; return 1; }
static void xSemaphoreGive(int *l) { if (!*l) abort(); *l = 0; }
int64_t UP = 1000000, CLOCK; char root[256], out[1 << 16];
int talking, rec, ota, test, silent, moving, nocard, awake, home = 1, chimes, buzzes, wakes, opened, badwrite;
static int64_t esp_timer_get_time(void) { return UP; }
static time_t fake_time(time_t *t) { (void)t; return CLOCK; }
void use_log(const char *f, ...) { size_t k = strlen(out); va_list a; va_start(a, f); vsnprintf(out + k, sizeof(out) - k, f, a); va_end(a); strcat(out, "\n"); }
static void vTaskDelay(int ms) { UP += ms * 1000; }
static bool nav_still(void) { return !moving; } static bool talk_busy(void) { return talking; } static bool live_busy(void) { return false; }
static bool audio_note_active(void) { return rec; } static bool ota_pulling(void) { return ota; } static bool sonos_test_on(void) { return test; }
static bool audio_incognito(void) { return silent; } static bool storage_ready(void) { return !nocard; }
static bool app_screen_awake(void) { return awake; } static bool watch_home_quiet(void) { return home && !moving; }
static void audio_chime(bool r) { (void)r; if (silent) abort(); chimes++; } static bool haptic_play_named(const char *n) { buzzes += !strcmp(n, "success"); return true; }
static void app_post(int e, int a) { (void)a; if (e == EV_REMIND) { wakes++; awake = 1; } }
static void bsp_display_lock(int w) { (void)w; } static void bsp_display_unlock(void) {} static void watch_open_now(void) { opened++; } static int lv_async_call(void (*f)(void *), void *a) { f(a); return 1; }
static void sp_device_text(char *s) { (void)s; }
// the alerts
static struct { char id[24], title[48], line[100]; } al[8];
void watch_reminder(const char *id, const char *t, const char *l, int64_t at) { (void)at; for (int i = 0; i < 8; i++) if (!*al[i].id) { strcpy(al[i].id, id); strcpy(al[i].title, t); strcpy(al[i].line, l); return; } abort(); }
bool watch_reminder_up(const char *id) { for (int i = 0; i < 8; i++) if (!strcmp(al[i].id, id)) return true; return false; }
void watch_cam_local_drop(const char *id) { for (int i = 0; i < 8; i++) if (!strcmp(al[i].id, id)) { al[i].id[0] = 0; remind_cards_changed(); } }
static int job; void watch_reminders_job(void) { job = 1; }
static FILE *fopen_(const char *p, const char *m) { return badwrite && *m == 'w' ? NULL : fopen(p, m); }
#define fopen fopen_
#define time fake_time
#define mkdir(d, m) (void)(d)
static char PATH_[300], PART_[300];
"""
TAIL = r"""
void boot(const char *dir, int64_t at) {
    snprintf(PATH_, 300, "%s/r.txt", dir); snprintf(PART_, 300, "%s/r.new", dir);
    s_n = 0; s_ver = s_kept = 0; s_next = 0; s_work = false; s_job_at = s_held_at = s_open_until = s_put_at = s_base = 0; s_felt_at = -1; s_tries = 0; s_want_act = 0;
    memset(s_it, 0, sizeof(s_it)); memset(al, 0, sizeof(al)); job = 0; UP = 1000000; CLOCK = at; awake = 0; out[0] = 0;
    remind_init();
}
void pass(int ms) { while (ms > 0) { const int64_t was = UP; UP += 100000; CLOCK += UP / 1000000 - was / 1000000; remind_tick(); if (job) { job = 0; remind_job(); } ms -= 100; } }
const char *said(void) { static char b[1 << 16]; strcpy(b, out); out[0] = 0; return b; }
const char *alerts(void) { static char b[2000]; b[0] = 0; for (int i = 0; i < 8; i++) if (*al[i].id) { strcat(b, al[i].title); strcat(b, "|"); strcat(b, al[i].line); strcat(b, "\n"); } return b; }
const char *alert_id(int k) { for (int i = 0; i < 8; i++) if (*al[i].id && !k--) return al[i].id; return ""; }
int waiting(void) { return rl_waiting(s_it, s_n); } int kept(void) { return s_n; } int idle(void) { return !s_next && !s_work; }
int64_t when_(const char *w, int64_t now, int *r, char *kind) { rl_item_t x = { 0 }; *r = rl_when(w, now, &x); *kind = x.kind; return x.at; }
void route(const char *w, char *o) { rl_ask_t a; rl_route(w, &a); sprintf(o, "%c%c%d|%s|%s", a.act, a.only ? a.only : '-', a.repeat, a.when, a.text); }
void go(int64_t at, int64_t now, int64_t held, int talk, int sil, int64_t since, char *o) { rl_due_t d = { .at = at, .now = now, .held_s = held, .talk = talk, .silent = sil, .since_s = since }; rl_go_t g = rl_go(&d);
    sprintf(o, "%s%s%s%s", g.show ? "card " : "", g.sound ? "sound " : "", g.buzz ? "buzz " : "", g.wake ? "wake" : ""); }
void clean(char *o, int n, const char *s) { rl_clean(o, n, s); }
const char *tool_json(void) { return RL_TOOL_JSON; }
int wrap(char *o, int n, const char *text) { return lt_output(o, n, "call_1", text); }
"""


def at(*a, fold=0):
    return int(dt.datetime(*a, tzinfo=LA, fold=fold).timestamp())


def build():
    d = pathlib.Path(tempfile.mkdtemp())
    src = re.sub(r'#define (DIR|PATH|PART) .*\n', "", re.sub(r'#include [^\n]*\n', "", read("remind.c")))
    (d / "t.c").write_text(SHIM + "#define DIR root\n#define PATH PATH_\n#define PART PART_\n" + src + TAIL)
    so = d / "t.so"
    subprocess.run(["cc", "-std=gnu11", "-shared", "-fPIC", "-g", "-O1", "-fsanitize=undefined", "-fno-sanitize-recover=all", "-Wall", "-Werror", "-Wno-unused-function",
                    "-DLIVE_LOGIC_TEST", "-I", str(FW), "-o", str(so), str(d / "t.c")] +
                   [str(FW / f) for f in ("remind_logic.c", "cam_alert_logic.c", "live_tools_logic.c", "vnotes_logic.c")] + ["-lm"], check=True)
    c = ctypes.CDLL(str(so))
    for f in ("said", "alerts", "alert_id", "tool_json"):
        getattr(c, f).restype = ctypes.c_char_p
    I = ctypes.c_int64
    c.when_.restype = c.rl_deep_s.restype = c.remind_next.restype = I
    c.when_.argtypes = [ctypes.c_char_p, I, ctypes.c_void_p, ctypes.c_void_p]
    c.boot.argtypes = [ctypes.c_char_p, I]
    c.rl_deep_s.argtypes, c.rl_deep_up.argtypes = [I, I, I], [I, I]
    c.go.argtypes = [I, I, I, ctypes.c_int, ctypes.c_int, I, ctypes.c_char_p]
    c.remind_tap.restype = c.remind_asks.restype = c.rl_deep_up.restype = ctypes.c_bool
    c.remind_words.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_size_t]
    c.remind_tool.argtypes = [ctypes.c_char_p] * 4 + [ctypes.c_size_t]
    return c


class Base(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        import os
        import time
        os.environ["TZ"] = re.search(r'config PUFFS_TZ\n.*?default "([^"]+)"', read("Kconfig.projbuild"), re.S).group(1)
        time.tzset()
        cls.c = build()

    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.file = pathlib.Path(self.dir) / "r.txt"
        for k in ("talking rec ota test silent moving nocard badwrite chimes buzzes wakes opened").split():
            self.put(k, 0)
        self.put("home", 1)
        self.logs = ""

    def put(self, k, v):
        ctypes.c_int.in_dll(self.c, k).value = v

    def n(self, k):
        return ctypes.c_int.in_dll(self.c, k).value

    def felt(self):
        return self.n("chimes"), self.n("buzzes")

    def boot(self, *a):
        self.c.boot(self.dir.encode(), at(*a) if len(a) > 1 else a[0])

    def say(self, words):
        b = ctypes.create_string_buffer(1000)
        self.assertTrue(self.c.remind_asks(words.encode()), words)
        self.c.remind_words(words.encode(), b, 1000)
        return b.value.decode()

    def tool(self, act, when="", text=""):
        b = ctypes.create_string_buffer(1000)
        self.c.remind_tool(act.encode(), when.encode(), text.encode(), b, 1000)
        return b.value.decode()

    def run_(self, s):
        self.c.pass_(int(s * 1000)) if hasattr(self.c, "pass_") else getattr(self.c, "pass")(int(s * 1000))

    def alerts(self):
        return self.c.alerts().decode().splitlines()

    def when(self, words, now):
        r, k = ctypes.c_int(), ctypes.create_string_buffer(2)
        t = self.c.when_(words.encode(), now, ctypes.byref(r), k)
        return t if r.value == 0 else ["", "none", "bad", "past", "far", "repeat"][r.value]


class Times(Base):
    NOW = at(2027, 1, 13, 14, 15)     # a Wednesday

    def test_times(self):
        for w, t in {
            "at 5": (2027, 1, 13, 17), "at 2": (2027, 1, 14, 14), "at 12": (2027, 1, 14, 12), "today at 1:30": (2027, 1, 14, 13, 30), "at 9": (2027, 1, 13, 21), "tomorrow at 5": (2027, 1, 14, 17), "tomorrow at 12": (2027, 1, 14, 12),
            "tomorrow at 11": (2027, 1, 14, 11), "friday at 6:30": (2027, 1, 15, 18, 30), "friday at 7": (2027, 1, 15, 7), "wednesday at 9": (2027, 1, 13, 21), "tomorrow morning at 5": (2027, 1, 14, 5),
            "tonight at 12": (2027, 1, 14, 0), "in 3 days at 5": (2027, 1, 16, 17), "quarter to one": (2027, 1, 14, 12, 45), "at 5 pm": (2027, 1, 13, 17), "5pm": (2027, 1, 13, 17), "at 1 pm": (2027, 1, 14, 13), "at 9 a.m.": (2027, 1, 14, 9),
            "tomorrow 8 am": (2027, 1, 14, 8), "tomorrow at 8": (2027, 1, 14, 8), "tomorrow evening at 8": (2027, 1, 14, 20), "tonight at 9": (2027, 1, 13, 21),
            "noon tomorrow": (2027, 1, 14, 12), "midnight": (2027, 1, 14, 0), "half past six": (2027, 1, 13, 18, 30), "quarter to 7": (2027, 1, 13, 18, 45), "ten to five": (2027, 1, 13, 16, 50),
            "17:30": (2027, 1, 13, 17, 30), "08:00": (2027, 1, 14, 8), "friday at noon": (2027, 1, 15, 12), "wednesday at 9 am": (2027, 1, 20, 9), "the 5th at 9 am": (2027, 2, 5, 9),
            "March 3rd at 10:30 am": (2027, 3, 3, 10, 30), "Jan 2 at 9 am": (2028, 1, 2, 9), "2027-02-03 15:00": (2027, 2, 3, 15), "2027-02-03T07:05": (2027, 2, 3, 7, 5),
            "in two weeks at 9 am": (2027, 1, 27, 9), "in 3 days": (2027, 1, 16, 14, 15), "the day after tomorrow at 7 am": (2027, 1, 15, 7), "eight thirty pm": (2027, 1, 13, 20, 30),
        }.items():
            self.assertEqual(self.when(w, self.NOW), at(*t), w)
        for w, s in {"in 20 minutes": 1200, "20 minutes": 1200, "half an hour": 1800, "an hour and a half": 5400, "1 hour 5 minutes": 3900, "two and a half minutes": 150, "90 seconds": 90,
                     "2.5 hours": 9000, "forty five minutes": 2700, "three quarters of an hour": None}.items():
            if s:
                self.assertEqual(self.when(w, self.NOW), self.NOW + s, w)
        for w, r in {"": "none", "tomorrow": "none", "soon": "none", "at 25": "bad", "February 30 at 9": "bad", "2027-13-01 10:00": "bad", "2027-01-13 09:00": "past", "2026-12-01 09:00": "past",
                     "in 13 months": "far", "2028-06-01 09:00": "far", "every day at 8": "repeat", "mondays at 9": "repeat", "every 2 hours": "repeat", "daily at 9": "repeat", "in 0 minutes": "bad"}.items():
            self.assertEqual(self.when(w, self.NOW), r, w)

    def test_ends_of_days_months_and_years(self):
        self.assertEqual(self.when("at 12:10 am", at(2027, 1, 31, 23, 50)), at(2027, 2, 1, 0, 10))
        self.assertEqual(self.when("tomorrow at 8 am", at(2026, 12, 31, 20)), at(2027, 1, 1, 8))
        self.assertEqual(self.when("the 31st at 8 am", at(2027, 1, 31, 20)), at(2027, 3, 31, 8))
        self.assertEqual(self.when("tomorrow at 8 am", at(2028, 2, 28, 20)), at(2028, 2, 29, 8))
        self.assertEqual(self.when("February 29 at 8 am", at(2027, 6, 1, 8)), at(2028, 2, 29, 8))
        self.assertEqual(self.when("February 29 at 8 am", at(2026, 1, 1, 8)), "far")
        self.assertEqual(self.when("in a month at 9 am", at(2027, 1, 31, 8)), at(2027, 2, 28, 9))
        self.assertEqual(self.when("at 5", at(2027, 1, 13, 17)), at(2027, 1, 14, 17))      # right now is over
        for w, now, t in (("at 5", (2, 0), (13, 5)), ("at 2", (3, 0), (13, 14)), ("at 12", (0, 30), (13, 12)), ("at 5", (5, 59), (13, 17)), ("at 5", (6, 0), (13, 17)), ("tomorrow at 5", (2, 0), (14, 17)),
                          ("at 8", (7, 0), (13, 8)), ("at 8", (9, 0), (13, 20)), ("at 8", (21, 0), (14, 8)), ("at 12", (11, 0), (13, 12)), ("at 12", (12, 0), (14, 12))):
            self.assertEqual(self.when(w, at(2027, 1, 13, *now)), at(2027, 1, *t), (w, now))

    def test_the_clock_changes(self):
        night = at(2027, 3, 13, 20)                                                        # it goes on in this night
        self.assertEqual(self.when("tomorrow at 8 am", night), at(2027, 3, 14, 8))
        self.assertEqual(self.when("tomorrow at 2:30 am", night), at(2027, 3, 14, 3, 30))  # skipped: as long after
        self.assertEqual(self.when("in 12 hours", night), night + 12 * 3600)
        back = at(2027, 11, 6, 20)
        self.assertEqual(self.when("tomorrow at 1:30 am", back), at(2027, 11, 7, 1, 30))   # twice: the first
        self.assertEqual(self.when("tomorrow at 8 am", back), at(2027, 11, 7, 8))
        self.assertEqual(self.when("at 1:30 am", at(2027, 11, 7, 1, 45)), at(2027, 11, 8, 1, 30))

    def test_what_they_said(self):
        b = ctypes.create_string_buffer(400)
        for w, r in {
            "Remind me at 5 to call the plumber.": "s-0|at 5|call the plumber", "remind me to take out the bins tomorrow at 8 am": "s-0|tomorrow at 8 am|take out the bins",
            "remind me in 20 minutes to check the oven": "s-0|in 20 minutes|check the oven", "tomorrow at 8 remind me to call": "s-0|tomorrow at 8|call",
            "remind me at 5 that dinner is at 7": "s-0|at 5|dinner is at 7", "Set a timer for 10 minutes": "tt0|10 minutes|", "timer for 5 minutes for the pasta": "tt0|5 minutes|pasta",
            "set a 20-minute timer": "tt0|20-minute|", "set a pasta timer for 12 minutes": "tt0|12 minutes|pasta", "Set a reminder to call the plumber at 5 PM today.": "sr0|at 5 PM today|call the plumber",
            "what reminders do I have": "lr0||", "how long is left on my timer": "lt0||", "cancel the pasta timer": "ct0||pasta", "cancel the 5 o'clock reminder": "cr0|5 o'clock|",
            "cancel my reminder about the bins": "cr0||bins", "cancel all reminders": "ar0||", "cancel all": "a-0||", "remind me to call the bank": "s-0||call the bank",
            "remind me to pick up every kid at 4": "s-0|at 4|pick up every kid", "set an alarm for 7": "s-0|for 7|",
        }.items():
            self.c.route(w.encode(), b)
            self.assertEqual(b.value.decode(), r, w)
        for w in ("remind me every day at 8 to stretch", "remind me on Mondays at 9 to water the plants", "set a reminder for every weekday at 7"):
            self.c.route(w.encode(), b)
            self.assertEqual(b.value[2:3], b"1", w)

    def test_text_is_cut_on_a_letter(self):
        b = ctypes.create_string_buffer(81)
        self.c.clean(b, 81, ("é" * 60).encode())
        self.assertEqual(b.value.decode(), "é" * 40)
        self.c.clean(b, 81, b"  a\nb\t\x01 c\xff\xc3 ")
        self.assertEqual(b.value, b"a b c")


class OnPuffs(Base):
    DAY = (2027, 1, 13, 14, 15)

    def tearDown(self):
        self.logs += self.c.said().decode()
        for w in ("plumber", "pasta", "bins", "zebra"):
            self.assertNotIn(w, self.logs.lower())

    def test_set_and_go_off(self):
        self.boot(*self.DAY)
        self.assertTrue(self.c.idle())
        t = self.say("Remind me at 2:16 to call the plumber")
        self.assertIn("is set: 2:16 PM today, for: call the plumber", t)
        self.assertIn("call the plumber", self.file.read_text())
        self.run_(58)
        self.assertEqual((self.alerts(), self.felt()), ([], (0, 0)))
        self.run_(3)
        self.assertEqual((self.alerts(), self.felt()), (["Reminder|call the plumber"], (1, 1)))
        self.assertEqual((self.n("wakes"), self.n("opened")), (1, 1))
        self.assertRegex(self.c.said().decode(), r"one went off [01] s late")
        self.run_(40)
        self.assertEqual((self.felt(), self.c.kept(), self.c.waiting()), ((1, 1), 1, 0))
        self.assertTrue(self.c.remind_tap(self.c.alert_id(0), b"Done"))
        self.run_(40)
        self.assertEqual((self.alerts(), self.c.kept()), ([], 0))
        self.assertNotIn("plumber", self.file.read_text())
        self.assertTrue(self.c.idle())                                   # nothing to do per pass again

    def test_timer_and_snooze(self):
        self.boot(*self.DAY)
        self.assertIn("The timer is set: 1 minute, at 2:16 PM today", self.say("set a timer for 1 minute"))
        self.assertIn("a timer, 1 minute left", self.say("how long is left"))
        self.run_(61)
        self.assertEqual(self.alerts(), ["Timer|Time's up: 1 minute"])
        self.assertFalse(self.c.remind_asks(b"how long is left"))        # none runs: not ours
        self.assertFalse(self.c.remind_tap(b"cam-1", b"Done"))
        self.assertFalse(self.c.remind_tap(self.c.alert_id(0), b"Ask"))
        self.assertTrue(self.c.remind_tap(self.c.alert_id(0), b"Snooze"))
        self.run_(598)
        self.assertEqual(self.alerts(), [])
        self.run_(4)
        self.assertEqual(self.alerts(), ["Timer|1 minute"])

    def test_asks_when(self):
        self.boot(*self.DAY)
        self.assertIn("ask when", self.say("remind me to call the plumber"))
        self.assertIn("5:00 PM today, for: call the plumber", self.say("At 5."))
        self.assertFalse(self.c.remind_asks(b"at 6"))
        self.assertIn("ask for how long", self.say("set a timer"))
        self.run_(61)
        self.assertFalse(self.c.remind_asks(b"ten minutes"))
        self.assertIn("can't repeat", self.say("remind me every day at 8 to stretch"))
        self.assertIn("a year ahead", self.tool("set", "2029-01-01 10:00", "x"))
        self.assertIn("ask when", self.tool("set", "", "x"))
        self.assertEqual(self.c.waiting(), 1)

    def test_no_clock_no_card_no_write(self):
        self.boot(1000)
        for w in ("remind me at 5 to call", "set a timer for 5 minutes"):
            self.assertIn("doesn't know the time yet", self.say(w))
        self.boot(*self.DAY)
        self.put("nocard", 1)
        self.assertIn("it isn't there", self.say("remind me at 5 to call"))
        self.put("nocard", 0)
        self.assertIn("is set", self.say("remind me at 4 to look"))
        kept = self.file.read_text()
        for k in ("badwrite", "moving"):
            self.put(k, 1)
            self.assertIn("Nothing was set: Puffs' SD card", self.say("remind me at 5 to call"))
            self.put(k, 0)
            self.assertEqual((self.c.waiting(), self.file.read_text()), (1, kept))

    def test_after_a_restart(self):
        self.boot(*self.DAY)
        self.say("remind me at 3 to look at the zebra")
        self.say("remind me at 6 to call")
        self.say("set a timer for 20 minutes")
        self.boot(2027, 1, 13, 15, 40)                                   # off over two of them
        self.assertEqual(self.c.waiting(), 3)
        self.run_(5)
        self.assertEqual(self.alerts(), ["Timer, 2:35 PM|Time's up: 20 minutes", "Reminder, 3:00 PM|look at the zebra"])
        self.assertEqual(self.felt(), (0, 1))                            # late: no sound, and one buzz for both
        self.run_(40)
        self.boot(2027, 1, 14, 9, 0)
        self.assertEqual(len(self.alerts()), 2)                          # not put away: there again, quietly
        self.run_(5)
        self.assertEqual(self.alerts()[2], "Reminder, Jan 13, 6:00 PM|call")

    def test_a_cut_off_rename(self):
        self.boot(*self.DAY)
        self.say("remind me at 6 to call")
        self.file.rename(self.file.with_name("r.new"))
        self.boot(*self.DAY)
        self.assertEqual(self.c.waiting(), 1)

    def test_a_corrupt_file(self):
        t = at(2027, 1, 13, 18)
        good = f"WP 1800000001 {t} 0 2027-01-13T18:00|call\n"
        self.file.write_bytes(b"PRM1\n" + good.encode() + b"garbage\nWP 5 99 0 2027-01-13T18:00|old\nWP 1800000002 " + str(t).encode() + b" 0 2027-02-31T18:00|no such day\n\x00\xff\n" +
                              good.encode() + b"XP 1800000003 " + str(t).encode() + b" 0 2027-01-13T18:00|kind\n" + b"a" * 900 + b"\nTP 1800000004 " + str(t + 60).encode() + b" 60 0000-00-00T00:00|\nWP 18000")
        self.boot(*self.DAY)
        self.assertEqual(self.c.waiting(), 1)                            # (a NUL ends what can be read)
        self.file.write_bytes(self.file.read_bytes().replace(b"\x00", b"?"))
        self.boot(*self.DAY)
        self.assertEqual(self.c.waiting(), 2)
        self.assertIn("8 lines not read", self.c.said().decode())

    def test_twenty(self):
        self.boot(*self.DAY)
        for i in range(20):
            self.assertIn("is set", self.tool("set", f"2027-01-14 10:{i:02d}", "x" * 200))
        self.assertIn("20 are waiting already", self.tool("set", "at 5", "one more"))
        self.assertIn("set already", self.tool("set", "2027-01-14 10:03", "x" * 200))
        t = self.tool("list")
        self.assertLess(len(t.encode()), 1000)
        self.assertRegex(t, r"and \d+ more$")
        self.boot(*self.DAY)
        self.assertEqual(self.c.waiting(), 20)
        self.assertIn("Cancelled", self.tool("cancel_all"))
        self.assertEqual(self.c.waiting(), 0)
        self.assertIn("No reminders", self.tool("list"))

    def test_cancel(self):
        self.boot(*self.DAY)
        for w in ("remind me at 5 to call the plumber", "remind me at 6 to call the bank", "set a pasta timer for 30 minutes", "set a timer for 10 minutes"):
            self.say(w)
        self.assertIn("2 fit. Ask which one: 5:00 PM today: call the plumber; 6:00 PM today: call the bank", self.say("cancel the reminder to call"))
        self.assertIn("none fits", self.say("cancel the reminder about the zebra"))
        self.assertEqual(self.c.waiting(), 4)
        self.assertIn("Cancelled: 6:00 PM today: call the bank", self.say("cancel the 6 o'clock reminder"))
        self.assertIn("Cancelled: a timer, 10 minutes left", self.say("cancel the 10 minute timer"))
        self.assertIn("Cancelled: a timer: pasta", self.say("cancel my timer"))
        self.assertIn("Cancelled: 5:00 PM", self.tool("cancel", "", "plumber"))
        self.assertIn("nothing was cancelled", self.say("cancel all reminders"))

    def test_the_clock_is_put_right(self):
        self.boot(*self.DAY)
        self.say("set a timer for 10 minutes")
        self.say("remind me at 2:45 to call")
        self.run_(1)
        clock = ctypes.c_int64.in_dll(self.c, "CLOCK")
        clock.value += 1200                                              # it was 20 minutes behind
        self.run_(2)
        self.assertEqual(self.alerts(), [])
        self.run_(590)
        self.assertEqual(self.alerts(), [])
        self.run_(10)
        self.assertEqual(self.alerts(), ["Timer|Time's up: 10 minutes", "Reminder|call"][:len(self.alerts())])
        self.run_(5)
        self.assertEqual(len(self.alerts()), 2)                          # 2:45 by the clock put right

    def test_several_at_once(self):
        self.boot(*self.DAY)
        for w in "abc":
            self.tool("set", "2:16 pm", w)
        self.say("set a timer for 5 minutes")                            # made in the same second: still 5 minutes
        self.run_(60.5)
        self.assertEqual(len(self.alerts()), 1)
        self.run_(4)
        self.assertEqual((self.alerts(), self.felt()), ([f"Reminder|{w}" for w in "abc"], (1, 1)))
        self.run_(240)
        self.assertEqual(self.alerts()[3], "Timer|Time's up: 5 minutes")

    def test_held(self):
        for k, why in {"talking": "a talk", "rec": "a recording", "ota": "an install", "test": "the silent test", "moving": "a finger"}.items():
            self.setUp()
            self.boot(*self.DAY)
            self.tool("set", "in 1 minute", "x")
            self.put(k, 1)
            self.run_(90)
            self.assertEqual(self.alerts(), [], k)
            self.assertEqual(self.c.said().decode().count(f"held by {why}"), 1)   # said once
            self.put(k, 0)
            self.run_(2)
            self.assertEqual((len(self.alerts()), self.felt()), (1, (1, 1)), k)
        self.setUp()
        self.boot(*self.DAY)
        self.tool("set", "in 1 minute", "x")
        self.put("talking", 1)
        self.run_(178)
        self.assertEqual(self.alerts(), [])
        self.run_(5)
        self.assertEqual((len(self.alerts()), self.felt(), self.n("wakes")), (1, (0, 0), 0))   # 2 minutes: its card, nothing in the talk

    def test_night_and_silent(self):
        o = ctypes.create_string_buffer(64)
        day, night, t930, t7 = at(2027, 1, 13, 15), at(2027, 1, 13, 23), at(2027, 1, 13, 21, 30), at(2027, 1, 14, 7)
        for a, now, held, talk, sil, since, want in (
                (day, day + 1, 0, 0, 0, -1, "card sound buzz wake"), (day, day + 1, 0, 0, 1, -1, "card wake"), (night, night + 1, 0, 0, 0, -1, "card buzz wake"),
                (night, night + 1, 0, 0, 1, -1, "card buzz wake"), (t930 - 60, t930 + 5, 65, 0, 0, -1, "card "), (t930, t930, 0, 0, 0, -1, "card buzz wake"),
                (t7 - 1, t7 - 1, 0, 0, 0, -1, "card buzz wake"), (t7, t7, 0, 0, 0, -1, "card sound buzz wake"), (day, day + 301, 0, 0, 0, -1, "card buzz wake"),
                (day, day + 301, 0, 0, 1, -1, "card wake"), (day, night, 0, 0, 0, -1, "card "), (day, day + 90, 90, 1, 0, -1, ""), (day, day + 121, 121, 1, 0, -1, "card "),
                (day, day + 1, 0, 0, 0, 3, "card wake"), (day, day + 1, 0, 0, 0, 15, "card sound buzz wake")):
            self.c.go(a, now, held, talk, sil, since, o)
            self.assertEqual(o.value.decode(), want, (a, now, held, talk, sil))
        self.boot(*self.DAY)
        self.assertIn("only buzzes", self.say("remind me at 11 pm to sleep"))

    def test_deep_sleep_ends_in_time(self):
        t, now = at(2027, 1, 13, 15), at(2027, 1, 13, 14)
        self.assertEqual(self.c.rl_deep_s(0, now, 300), 300)              # none: as before
        self.assertEqual(self.c.rl_deep_s(t, now, 300), 300)
        self.assertEqual(self.c.rl_deep_s(t, t - 100, 300), 88)
        self.assertEqual(self.c.rl_deep_s(t, t + 5, 300), 1)
        self.assertEqual(self.c.rl_deep_s(t, now, 0), 3588)
        self.assertEqual(self.c.rl_deep_s(t, 1000, 300), 300)             # no clock
        self.assertEqual([self.c.rl_deep_up(*a) for a in ((0, now), (t, now), (t, t - 12), (t, t + 60), (t, 5))], [False, False, True, True, False])
        self.boot(*self.DAY)
        self.assertEqual(self.c.remind_next(), 0)
        self.tool("set", "at 3 pm", "x")
        self.assertEqual(self.c.remind_next(), t)
        p = read("pwrsleep.c")
        self.assertLess(p.index("s_due = remind_next();"), p.rindex("arm_and_sleep();"))
        self.assertIn("rl_deep_s(s_due, time(NULL), USB_CHECK_MIN * 60)", p)
        self.assertIn("if (p.ok && !p.usb && !up) arm_and_sleep();", p)


class Wiring(Base):
    def test_the_tool(self):
        j = json.loads(self.c.tool_json())
        self.assertTrue(j["strict"])
        self.assertEqual(sorted(j["parameters"]["required"]), sorted(j["parameters"]["properties"]))
        sys.path.insert(0, str(ROOT / "companion"))
        import puffs_live_memory
        mac = puffs_live_memory.CallTools.REMIND
        self.assertEqual((mac["name"], mac["description"], mac["input_schema"]), (j["name"], j["description"], j["parameters"]))
        self.assertLess(len(self.c.tool_json()), 800)
        b = ctypes.create_string_buffer(2600)
        self.assertTrue(self.c.wrap(b, 2600, 'is set, for: say "hi" \\ there'.encode()))
        self.assertIn('say "hi" \\ there', json.loads(b.value)["item"]["output"])

    def test_the_made_up_one(self):
        n, r = (FW / "nav.c").read_text(), (FW / "remind.c").read_text()
        self.assertIn('"remindtest "', n)
        f = r[r.index("bool remind_practice(int minutes)"):]
        self.assertIn("if (strcmp(s_it[i].text, PRACTICE)) continue;", f)   # never one of theirs

    def test_now_is_drawn_in_lvgls_own_task(self):
        r = (FW / "remind.c").read_text()
        self.assertIn("lv_async_call(open_now, NULL);", r[r.index("void remind_tick(void)"):])

    def test_an_old_kit(self):
        sys.path.insert(0, str(ROOT / "companion"))
        import puffs_live
        b = ctypes.create_string_buffer(b"Sent. Puffs can't set reminders yet: if asked, say so. Your backend can still search.")
        self.c.rl_unsay(b)
        self.assertEqual(b.value, b"Sent. Your backend sets reminders and timers. Your backend can still search.")
        now = ctypes.create_string_buffer(puffs_live.SOLO.encode())
        self.c.rl_unsay(now)
        self.assertEqual(now.value.decode(), puffs_live.SOLO)

    def test_its_places(self):
        lt, lv, w, m = read("live_tools.c"), read("live.c"), read("watch.c"), read("main.c")
        self.assertIn("FR_TOOL_JSON, RL_TOOL_JSON,", lv)
        self.assertIn('sync_away() ? "" : "&first=1&remind=1"', lv)
        self.assertLess(lt.index("if (!draw && remind_asks(words)) {"), lt.index("} else if (first) {"))
        self.assertLess(m.index("if (remind_tap(tid, word)) break;"), m.index("if (live_chat_tap(tid, word)) break;"))
        self.assertLess(m.index("    watch_init();"), m.index("    remind_init();"))
        self.assertLess(w.index("if (remind_id(id) && !s_open_listen) return;"), w.index("post_job(J_SAY, id"))   # the Mac isn't asked to read one out
        self.assertIn("if (k >= 0 && remind_id(id)) remind_cards_changed();", w)
        self.assertEqual(len(re.search(r"typedef enum \{ (J_SAY[^}]*)\} jkind_t", w).group(1).split(",")), len(re.search(r'N\[\] = \{ ("a spoken turn"[^}]*)\}', w).group(1).split('", "')))
        tick = re.search(r"void remind_tick\(void\)\n\{(.*?)\n\}", read("remind.c"), re.S).group(1)
        self.assertLess(tick.index("if (!next && !atomic_load(&s_work)) return;"), tick.index("now_s()"))
        for f in ("remind.c", "live_tools.c"):
            for line in re.findall(r"(?:use_log|ESP_LOG\w)\([^;]*;", read(f)):
                self.assertNotRegex(line, r"->text|\.text\b|a\.args|\bwords\b[,)]|, when|, what\b")


if __name__ == "__main__":
    unittest.main()
