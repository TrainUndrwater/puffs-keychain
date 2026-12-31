"""Now (29 Dec): a pull down on home brings in what matters now, as three fat rows: a long event or an
alert younger than half an hour, the weather that's coming, the music that plays or play again. Alerts is an app of its own, and
home's status bar is empty unless something is live. Made-up data only."""
import ctypes
import datetime as dt
import itertools
import os
import re
import subprocess
import tempfile
import time
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
TOP, WEATHER, BOTTOM, BRIGHT = range(4)
NO_TOP, EVENT, ALERT, BOTH = range(4)
NO_MUSIC, PLAYING, AGAIN = range(3)
NONE, SUN, CLOUD, RAIN, SNOW, NIGHT = range(6)
IDLE, STARTING, FAILED = range(3)


def read(n):
    return (FW / n).read_text()


def body(s, head):
    b = s[s.index(head):]
    return b[:b.index("\n}\n")]


class Place(ctypes.Structure):
    _fields_ = [("what", ctypes.c_int), ("x", ctypes.c_int), ("y", ctypes.c_int), ("w", ctypes.c_int), ("h", ctypes.c_int), ("r", ctypes.c_int), ("three", ctypes.c_bool)]


class Event(ctypes.Structure):
    _fields_ = [("title", ctypes.c_char * 48), ("start", ctypes.c_int64), ("end", ctypes.c_int64)]


class Words(ctypes.Structure):
    _fields_ = [("big", ctypes.c_char * 8), ("title", ctypes.c_char * 64), ("sub", ctypes.c_char * 40), ("less", ctypes.c_char * 24), ("ends", ctypes.c_bool)]


class Lib(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "now.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Wextra", "-Werror", "-I", str(FW), "-o", str(so), str(FW / "now_logic.c"),
                        str(FW / "now_pic.c"), str(FW / "ui_status_logic.c"), "-lm"], check=True)
        c = cls.c = ctypes.CDLL(str(so))
        c.now_fresh.argtypes = [ctypes.c_int64] * 2
        c.now_fresh.restype = c.now_again_tap.restype = c.now_again_step.restype = ctypes.c_bool
        c.now_top.argtypes = c.now_bottom.argtypes = [ctypes.c_bool] * 2
        c.now_rows.argtypes = [ctypes.c_int, ctypes.c_bool, ctypes.c_int, ctypes.POINTER(Place)]
        c.now_event.argtypes = [ctypes.POINTER(Event), ctypes.c_int, ctypes.c_int64]
        c.now_event_words.argtypes = [ctypes.POINTER(Event), ctypes.c_int64, ctypes.POINTER(Words)]
        c.now_music_draw.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int, ctypes.c_uint32, ctypes.c_bool]
        c.now_again_tap.argtypes = [ctypes.POINTER(ctypes.c_int), ctypes.POINTER(ctypes.c_int64), ctypes.c_int64]
        c.now_again_step.argtypes = [ctypes.POINTER(ctypes.c_int), ctypes.c_int64, ctypes.c_int64, ctypes.c_int]
        c.ui_status_home_bar.argtypes = [ctypes.c_bool] * 4
        c.now_card_dark.argtypes, c.now_card_dark.restype = [ctypes.c_uint32], ctypes.c_uint32

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()


class Logic(Lib):
    def test_every_combination(self):   # what each row holds; one with nothing goes, the others are centred
        for ev, al, wx, play, rec in itertools.product((False, True), repeat=5):
            t, b = self.c.now_top(ev, al), self.c.now_bottom(play, rec)
            self.assertEqual(t, BOTH if ev and al else EVENT if ev else ALERT if al else NO_TOP)
            self.assertEqual(b, PLAYING if play else AGAIN if rec else NO_MUSIC)
            r = (Place * 4)()
            n = self.c.now_rows(t, wx, b, r)
            self.assertEqual([x.what for x in r[:n]], [k for k, on in ((TOP, ev or al), (WEATHER, wx), (BOTTOM, play or rec), (BRIGHT, True)) if on])
            full = self.c.now_scroll_full(n)
            cells = [(x.y, x.w) for x in r[:n]]
            self.assertEqual({(x.h, x.r, x.x * 2 + x.w) for x in r[:n]}, {(104, 52, 466)})                    # one height, brightness too
            music, top = ({2: 430, 3: 410, 4: w}.get(n) for w in (372, 364))
            self.assertEqual([w for _, w in cells], [w for w, on in ((top, ev or al), (430, wx), (music, play or rec), (350, True)) if on])
            self.assertEqual(([y for y, _ in cells], full), {1: ([181], 0), 2: ([188, 307], 74), 3: ([128, 247, 366], 74), 4: ([62, 181, 300, 419], 127)}[n])
            self.assertEqual({b[0] - a[0] - 104 for a, b in zip(cells, cells[1:])}, {15} if n > 1 else set())
            for x in r[:n - 1] if n > 1 else r[:1]:                                                           # its corners on the round glass
                for cy in (x.y + x.r, x.y + x.h - x.r):
                    self.assertLessEqual(((233 - x.x - x.r) ** 2 + (cy - 233) ** 2) ** .5 + x.r, 232, (n, x.y, x.w))

    def test_brightness_is_under_the_glass_till_the_page_is_scrolled_up(self):   # 30 Dec
        h = read("now_logic.h")
        self.assertEqual(62 - int(re.search(r"NOW_BATT_Y (\d+)", h)[1]) - int(re.search(r"NOW_BATT_H (\d+)", h)[1]), 18)   # the battery over the first of three
        for own, full in ((307, 74), (366, 74), (419, 127)):
            y = [self.c.now_bright_y(s, own, full) for s in range(-40, full + 41)]
            self.assertEqual(y[40], 470)
            self.assertTrue(all(v >= 470 for v in y[:41]))                                                    # pulled past the top: still not there
            self.assertEqual(y[40 + full], own - full)
            self.assertEqual(y[40 + full] - (own - 119 - full + 104), 15)                                     # at the end: one gap under the last card
            self.assertTrue(all(a > b for a, b in zip(y, y[1:])))

    def test_the_music_card_says(self):   # its icon, its bars and its second line
        class Lines(ctypes.Structure):
            _fields_ = [("t", ctypes.c_char * 72 * 3), ("n", ctypes.c_int)]
        c = self.c
        c.now_music_says.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_bool, ctypes.c_char_p, ctypes.c_char_p, ctypes.POINTER(Lines)]
        for f in (c.now_shows_pause, c.now_bars_on):
            f.argtypes, f.restype = [ctypes.c_int, ctypes.c_int, ctypes.c_bool], ctypes.c_bool
        c.now_press_true.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_bool]
        PAUSE, PLAY, AGN, RETRY = 0, 1, 2, 3

        def says(st, what, last, where, why=""):
            o = Lines()
            c.now_music_says(st, what, last, where.encode(), why.encode(), o)
            return [bytes(o.t[i]).split(b"\0")[0].decode() for i in range(o.n)]
        self.assertEqual(says(IDLE, 0, False, "Kitchen + 2"), ["Kitchen + 2", "Kitchen"])
        self.assertEqual(says(IDLE, 0, False, "Kitchen"), ["Kitchen"])
        self.assertEqual(says(IDLE, 0, True, "Kitchen"), ["Play again in Kitchen", "Kitchen"])
        self.assertEqual(says(IDLE, 0, True, "Kitchen + 5"), ["Play again in Kitchen + 5", "Kitchen + 5", "Kitchen"])
        self.assertEqual(says(STARTING, AGN, True, "Kitchen"), ["Starting..."])
        self.assertEqual(says(STARTING, PLAY, False, "Kitchen"), ["Starting..."])
        self.assertEqual(says(RETRY, AGN, True, "Kitchen"), ["Retrying..."])
        self.assertEqual(says(STARTING, PAUSE, False, "Kitchen"), ["Kitchen"])
        self.assertEqual(says(FAILED, AGN, True, "Kitchen", "A made-up reason"), ["A made-up reason", "It didn't start"])
        self.assertEqual(says(FAILED, PLAY, False, "Kitchen"), ["It didn't start"])
        self.assertEqual(says(FAILED, PAUSE, False, "Kitchen"), ["It didn't pause"])
        for st, what, plays in itertools.product((IDLE, STARTING, FAILED, RETRY), (PAUSE, PLAY, AGN), (False, True)):
            asked = st in (STARTING, RETRY)
            self.assertEqual(c.now_shows_pause(st, what, plays), what != PAUSE if asked else plays)           # at the touch; back when it's refused
            self.assertEqual(c.now_bars_on(st, what, plays), plays and not (asked and what == PAUSE))
            self.assertEqual(c.now_press_true(st, what, plays), IDLE if plays == (what != PAUSE) else st)

    def test_the_button_asks_for_what_it_shows(self):
        n, m = read("now.c"), read("music.c")
        go = body(n, "static void play_go(void)")
        self.assertIn("music_now_press(plays)", go)
        self.assertLess(go.index("now_again_tap("), go.index("music_now_press("))                            # once a tap
        self.assertNotIn("nav_open_music", go)
        tap = body(n, "static void tap_go(void *u)")
        self.assertEqual(tap.count("play_go()"), 1)
        self.assertNotIn("music_again_play", tap)                                                            # elsewhere on the card: Music opens, nothing starts
        self.assertIn("T_MUSIC) { watch_close_now(\"music\"); nav_open_music_locked(); }", tap)
        press = body(m, "bool music_now_press(bool pause)")
        self.assertIn("play_pressed(pause)", press)                                                          # Music's own way in
        self.assertIn("play_send(pause)", press)
        act = m[m.index("            case J_ACT: {"):m.index("            case J_AGAIN:")]
        self.assertEqual(act.count("press_done("), 3)                                                        # each way it can end is told
        for t in (n, go, press):
            self.assertNotIn("toggle", t)

    def test_words_stay_on_the_glass(self):
        for y in range(40, 420):
            x = self.c.now_glass_x(y, y + 28, 10)
            for yy in (y, y + 28):
                self.assertLessEqual((x - 233) ** 2 + (yy - 233) ** 2, 233 ** 2 if x < 233 else 10 ** 9)
        self.assertEqual(self.c.now_glass_x(0, 5, 10), 233)

    def test_the_half_hour_edge(self):
        f, t = self.c.now_fresh, 1_800_000_000
        self.assertTrue(f(t, t))
        self.assertTrue(f(t, t + 1799))
        self.assertFalse(f(t, t + 1800))
        self.assertTrue(f(t, t - 60))      # the Mac's clock a minute ahead
        self.assertFalse(f(t, t - 3600))   # the time isn't set yet
        self.assertFalse(f(0, 100))

    def test_no_add_context_on_now(self):   # 29 Dec: on Now it says nothing of which alert it's for
        t = read("now.c") + read("now_logic.c") + read("now_logic.h")
        for gone in ("Add context", "T_ADD", "visitor(", "watch_open_alert_listen"):   # with or without a fresh alert
            self.assertNotIn(gone, t)
        self.assertIn('"Add context"', read("cam_alert.c"))   # over the alert's own video it stays

    def test_play_again_sends_once_a_tap(self):
        s, at, sent = ctypes.c_int(IDLE), ctypes.c_int64(0), 0
        for t in (1000, 1100, 1500, 9000):
            sent += self.c.now_again_tap(s, at, t)
        self.assertEqual((sent, s.value, at.value), (1, STARTING, 1000))
        self.assertFalse(self.c.now_again_step(s, at, 150999, 0))
        self.assertTrue(self.c.now_again_step(s, at, 151000, 0))       # no answer: it didn't start
        self.assertEqual(s.value, FAILED)
        self.assertFalse(self.c.now_again_step(s, at, 299000, 0))      # and it never tries by itself
        self.assertEqual(s.value, FAILED)
        self.assertTrue(self.c.now_again_tap(s, at, 99000))           # a tap does
        self.assertTrue(self.c.now_again_step(s, at, 99500, -1))
        self.assertEqual(s.value, FAILED)
        self.c.now_again_tap(s, at, 99600)
        self.assertTrue(self.c.now_again_step(s, at, 99700, 1))
        self.assertEqual(s.value, IDLE)

    def test_home_bar_one_thing_at_a_time(self):
        for on in itertools.product((False, True), repeat=4):
            want = next((i + 1 for i, x in enumerate(on) if x), 0)    # updating, drawing, music, a low battery
            self.assertEqual(self.c.ui_status_home_bar(*on), want, on)


class Events(Lib):
    """Longer than an hour only; which one, and its words. Made-up."""

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.tz = os.environ.get("TZ")
        os.environ["TZ"] = "America/Los_Angeles"
        time.tzset()

    @classmethod
    def tearDownClass(cls):
        os.environ.pop("TZ") if cls.tz is None else os.environ.__setitem__("TZ", cls.tz)
        time.tzset()
        super().tearDownClass()

    @staticmethod
    def at(h, m=0, d=29, mo=12): return int(dt.datetime(2026, mo, d, h, m).timestamp())

    def says(self, now, *evs):
        a = (Event * max(len(evs), 1))(*[Event(t.encode(), s, e) for t, s, e in evs])
        i = self.c.now_event(a, len(evs), now)
        if i < 0:
            return None
        w = Words()
        self.c.now_event_words(ctypes.byref(a[i]), now, ctypes.byref(w))
        return w.big.decode(), w.title.decode() + (" ends" if w.ends else ""), w.sub.decode()

    def test_before_and_under_way(self):
        e = ("Soccer", self.at(12), self.at(16))
        self.assertEqual(self.says(self.at(9), e), ("12", "Soccer", "Until 4 PM"))
        self.assertEqual(self.says(self.at(12), e), ("4", "Soccer ends", "4 h left"))
        self.assertEqual(self.says(self.at(14, 45), e), ("4", "Soccer ends", "1 h 15 min left"))
        self.assertEqual(self.says(self.at(15, 59), e), ("4", "Soccer ends", "1 min left"))
        self.assertIsNone(self.says(self.at(16), e))                    # gone as it ends

    def test_sixty_minutes_no_sixty_one_yes(self):
        self.assertIsNone(self.says(self.at(9), ("Call", self.at(12), self.at(13))))
        self.assertEqual(self.says(self.at(9), ("Call", self.at(16, 30), self.at(17, 31))), ("4:30", "Call", "Until 5:31 PM"))

    def test_two_at_once(self):
        a, b, c = ("A", self.at(9), self.at(17)), ("B", self.at(10), self.at(12)), ("C", self.at(14), self.at(16))
        self.assertEqual(self.says(self.at(11), a, b, c)[1], "B ends")   # the one that ends first
        self.assertEqual(self.says(self.at(13), a, b, c)[1], "A ends")   # what's on, before what's next
        self.assertEqual(self.says(self.at(8), c, b, a)[1], "A")

    def test_past_midnight(self):
        e = ("Party", self.at(21), self.at(2, d=30))
        self.assertEqual(self.says(self.at(20), e), ("9", "Party", "Until 2 AM"))
        self.assertEqual(self.says(self.at(0, 30, d=30), e), ("2", "Party ends", "1 h 30 min left"))
        self.assertEqual(self.says(self.at(20), ("Film", self.at(21), self.at(0, d=30)))[2], "Until midnight")

    def test_tomorrow_only_from_six_with_nothing_left(self):
        t, late = ("Swim meet", self.at(9, d=30), self.at(12, d=30)), ("Late", self.at(20), self.at(22))
        self.assertIsNone(self.says(self.at(17, 59), t))
        self.assertEqual(self.says(self.at(18), t), ("9", "Swim meet", "Tomorrow to noon"))
        self.assertEqual(self.says(self.at(18), t, late)[1], "Late")
        self.assertIsNone(self.says(self.at(18), ("Later", self.at(9, d=31), self.at(12, d=31))))

    def test_over_a_clock_change(self):   # 1 Nov 2026
        self.assertEqual(self.says(self.at(19, d=31, mo=10), ("Hike", self.at(9, d=1, mo=11), self.at(12, d=1, mo=11)))[2], "Tomorrow to noon")

    def test_never_in_the_log(self):
        for f in ("now.c", "watch.c"):
            for line in read(f).splitlines():
                if "use_log(" in line or "ESP_LOG" in line:
                    self.assertNotRegex(line, r"\bev\[|\be\.title|\be->title|s_shown\.e")


class Pictures(Lib):
    def test_every_code_has_its_sky(self):
        k = self.c.now_sky
        for codes, sky in (((0, 1), SUN), ((2, 3, 45, 48), CLOUD), ((51, 55, 61, 65, 66, 80, 82, 95, 99), RAIN), ((71, 75, 77, 85, 86), SNOW)):
            for c in codes:
                self.assertEqual(k(c, 1), sky, c)
                self.assertEqual(k(c, 0), NIGHT if sky == SUN else sky, c)
        for bad in ((-1, 1), (0, -1), (61, -1), (4, 1), (44, 1), (100, 0), (1000, 1)):
            self.assertEqual(k(*bad), NONE, bad)                      # unknown: the plain card

    def test_skies_differ_and_stay_inside(self):
        seen = set()
        for k in range(6):
            px = (ctypes.c_uint16 * (430 * 104 + 64))(*([0xABCD] * (430 * 104 + 64)))
            self.c.now_sky_draw(px, k)
            self.assertEqual(set(px[430 * 104:]), {0xABCD})
            seen.add(bytes(px)[:430 * 104 * 2])
            if k in (SUN, CLOUD, RAIN, SNOW, NIGHT):                  # under the words: only the even fade
                self.assertLessEqual(len(set(px[x + 40 * 430] for x in range(92, 320))), 80)
        self.assertEqual(len(seen), 6)

    def test_cover_at_the_left_then_its_colour_darker(self):
        n = 104
        cover = (ctypes.c_uint16 * (n * n))(*([0xFFE0] * (n * n)))
        px = (ctypes.c_uint16 * (430 * 104))()
        self.c.now_music_draw(px, cover, n, 0xFFFF00, False)
        self.assertEqual(set(px[y * 430 + x] for y in range(104) for x in range(104)), {0xFFE0})
        lum = lambda v: 0.3 * (v >> 11) / 31 + 0.59 * (v >> 5 & 63) / 63 + 0.11 * (v & 31) / 31  # noqa: E731
        a, b = lum(px[54 * 430 + 130]), lum(px[54 * 430 + 425])
        self.assertLess(b, a)
        self.assertLess(a, 0.42)                                      # white text reads on it, whatever the cover
        self.c.now_music_draw(px, cover, n, 0x26262B, True)           # play again: one colour
        self.assertLess(abs(lum(px[54 * 430 + 130]) - lum(px[54 * 430 + 425])), 0.03)

    def test_dark_enough_for_white(self):
        def rel(c):
            f = lambda v: v / 12.92 if v <= 0.03928 else ((v + 0.055) / 1.055) ** 2.4  # noqa: E731
            r, g, b = (f((c >> s & 255) / 255) for s in (16, 8, 0))
            return 0.2126 * r + 0.7152 * g + 0.0722 * b
        for c in (0xFFFFFF, 0xFFFF00, 0x00FF00, 0xFF0000, 0x0000FF, 0x808080, 0x102030, 0):
            self.assertGreaterEqual(1.05 / (rel(self.c.now_card_dark(c)) + 0.05), 4.5, hex(c))


class Present(unittest.TestCase):
    def test_built(self):
        c = read("CMakeLists.txt")
        for f in ("now.c", "now_logic.c", "now_pic.c"):
            self.assertIn(f'"{f}"', c)
        self.assertIn("IZ_ALERTS", read("icons_z.h"))

    def test_ready_before_the_pull(self):   # 29 Dec
        n, w, m = read("now.c"), read("watch.c"), read("music.c")
        self.assertNotIn("lv_timer_create", n)
        r = body(n, "void now_ready(void)")
        self.assertIn("if (!shown && !s_seed) pic_free(m->music ? &s_rec : &s_song);", r)   # one of the two at a time, never under the page
        self.assertIn("m->again = rec && !m->music;", n)
        self.assertLess(r.index("if (!awake || up || t < READY_START_MS || talk_busy() || live_busy()) return;"), r.index("lt_forecast_ask();"))
        self.assertLess(r.index("if (!watch_home_quiet()) return;"), r.index("lt_forecast_card_sync();"))   # the card never while a finger's down
        self.assertIn("now_ready();", body(w, "static void worker(void *arg)"))   # never on main's small stack
        self.assertIn("!ui_finger_down() && !list_moving()", body(w, "bool watch_home_quiet(void)"))
        self.assertLess(r.index("bsp_display_unlock()"), r.index("now_sky_draw(sky, k)"))   # drawn off the lock
        self.assertLess(r.index("now_music_draw(px, v.c"), r.rindex("bsp_display_lock(-1)"))
        self.assertNotIn("music_now_refresh", next(x for x in n.splitlines() if x.startswith("void now_opening(void)")))   # the pull asks for no words
        self.assertIn("now_opened();", body(w, "static void pull_done_open(void *o)"))
        self.assertIn("s_list_page == P_NOW", next(x for x in w.splitlines() if "now_changed()" in x))
        self.assertIn("if (kind[0]) weather_icon_ready(kind);", r)              # its small icon too
        self.assertNotIn("NOW_STATE_MS", m)                              # what's known shows, however old
        self.assertIn("live_busy() || (!s_open && !s_now_cover)", m)     # a cover still gives way to a talk
        self.assertIn("lt_forecast_card_sync", read("live_tools.c"))

    def test_no_volume(self):
        self.assertIsNone(re.search(r"volume", read("now.c"), re.I))

    def test_play_again_asks_the_speakers_first(self):
        m = read("music.c")
        j = m[m.index("case J_AGAIN:"):m.index("case J_ROOM:")]
        self.assertLess(j.index("playing_now()"), j.index("tap_play("))   # (a silent speaker: test_tap_play.py)
        self.assertEqual(read("now.c").count("music_again_play("), 1)

    def test_weather_opens_its_card_and_no_talk(self):
        n = read("now.c")
        t = body(n, "static void tap_go(void *u)")
        self.assertIn("lt_forecast_card(j, LT_CARD_MAX)", body(n, "static char *card_words(void)   "))
        self.assertIn("talk_busy() || live_busy()", t)
        for never in ("live_start", "talk_start", "live_tools_find"):
            self.assertNotIn(never, n)
        f = read("live_tools.c")
        line = next(x for x in f.splitlines() if "now forecast:" in x)
        self.assertNotIn("city", line)                                # the status and the time, never the place

    def test_the_icon_says_what_the_words_say(self):   # rain beside "Rainy tomorrow", whatever the sky is now
        f = read("forecast_logic.c")
        t = f[f.index('"%s tomorrow", strcmp(kind'):]
        self.assertLess(t.index('snprintf(out->kind, sizeof(out->kind), "%s", kind);'), t.index("return true;"))
        n = read("now.c")
        self.assertIn("weather_icon_white(c, w->kind)", body(n, "static void weather("))
        self.assertIn('"rain", "Rainy tomorrow"', n)                  # the made-up one too

    def test_made_up_cards_do_nothing(self):
        t = body(read("now.c"), "static void tap_go(void *u)")
        self.assertLess(t.index("if (s_seed)"), t.index("watch_open_alert_id"))

    def test_the_pill_takes_no_touch(self):
        u = read("ui_status.c")
        self.assertNotIn("lv_obj_add_flag(s_pill, LV_OBJ_FLAG_CLICKABLE", u)
        self.assertIn("lv_indev_add_event_cb(in, pill_touch, LV_EVENT_PRESSED, NULL);", u)

    def test_covers_drawn_once_a_song(self):
        c = body(read("now.c"), "static cover_t cover_in(const model_t *m)")
        self.assertIn("s_song.key != m->m_art", c)
        self.assertIn("s_rec.key != m->g_art", c)


ROWS = r"""#include "lvgl.h"
#include "lvgl_private.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "now_logic.h"
#include "now_pic.h"
#define heap_caps_free free
typedef struct { uint16_t *px; lv_image_dsc_t d; uint32_t key; } pic_t;
static void tappable(lv_obj_t *o, int what) { (void)o; (void)what; }
@FUNCS@
int main(void)
{
    lv_init(); lv_display_t *d = lv_display_create(466, 466); static uint8_t buf[466 * 466 * 2] __attribute__((aligned(64))); lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_obj_t *page = lv_screen_active(); lv_obj_set_style_bg_color(page, lv_color_black(), 0);
    int bad = 0; for (int four = 0; four < 2; four++) {
    now_place_t at[NOW_CELLS]; int n = now_rows(four ? TOP_ALERT : TOP_NONE, true, BOTTOM_PLAYING, at) - 1; lv_obj_clean(page);
    static pic_t pic[3]; static const uint16_t COL[3] = { 0xF800, 0x07E0, 0x001F };   /* the left third of each picture white: its cover */
    for (int i = 0; i < n; i++) {
        uint16_t *px = malloc(NOW_PIC_W * NOW_PIC_H * 2);
        for (int k = 0; k < NOW_PIC_W * NOW_PIC_H; k++) px[k] = k % NOW_PIC_W < NOW_COVER_W ? 0xFFFF : COL[i];
        pic_set(&pic[i], px, NOW_PIC_W, NOW_PIC_H, i + 1);
        row(page, &at[i], 0, &pic[i], at[i].what == NOW_WEATHER);
    }
    lv_obj_update_layout(page);
    lv_draw_buf_t *b = lv_snapshot_take(page, LV_COLOR_FORMAT_RGB565);
    printf("%d", n);
    for (int i = 0; i < n; i++) {
        const uint16_t *l = (const uint16_t *)(b->data + (at[i].y + at[i].h / 2) * b->header.stride);
        printf(" %04X/%04X", l[at[i].x + 60], l[at[i].x + at[i].w - 60]);
        int c = 0; while (l[at[i].x + c] == 0xFFFF) c++; printf(":%d", c);                                       /* its cover's width */
    }
    printf("; "); }
    return 0;
}
"""


ENDS = r"""
#include "lvgl.h"
#include "now_logic.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
LV_FONT_DECLARE(inter_semibold_29); LV_FONT_DECLARE(inter_semibold_26); LV_FONT_DECLARE(inter_semibold_24); LV_FONT_DECLARE(inter_semibold_20); LV_FONT_DECLARE(inter_medium_22); LV_FONT_DECLARE(inter_semibold_17); LV_FONT_DECLARE(oswald_58_time); LV_FONT_DECLARE(oswald_74_time); LV_FONT_DECLARE(oswald_54_time); LV_FONT_DECLARE(oswald_38_time);
#define EVENT_COL 0
#define T_EVENT 4
static lv_obj_t *flat(lv_obj_t *par, int w, int h, int r, uint32_t col) { lv_obj_t *o = lv_obj_create(par); lv_obj_remove_style_all(o); lv_obj_set_size(o, w, h); return o; }
static lv_obj_t *row(lv_obj_t *page, const now_place_t *p, int what, void *pic, bool sky) { lv_obj_t *c = flat(page, p->w, p->h, 0, 0); lv_obj_set_pos(c, p->x, p->y); return c; }
@FUNCS@
static int64_t at(int d, int h, int m) { struct tm t = { .tm_year = 126, .tm_mon = 11, .tm_mday = d, .tm_hour = h, .tm_min = m, .tm_isdst = -1 }; return mktime(&t); }
int main(void)
{
    setenv("TZ", "America/Los_Angeles", 1); tzset(); lv_init(); lv_display_create(466, 466);
    int bad = 0, n = 0, narrow = 999, less = 0;
    for (int rows = 1; rows <= 3; rows++) {
        now_place_t pl[NOW_CELLS]; now_rows(TOP_EVENT, rows > 1, rows > 2 ? BOTTOM_PLAYING : BOTTOM_NONE, pl);
        /* each day of a week, today and tomorrow, from and till every half hour, and one that's on */
        for (int day = 0; day < 7; day++) for (int kind = 0; kind < 3; kind++) for (int a = 0; a < 48; a += 1) for (int b = 1; b <= 47; b++) {
            if (b * 30 + 1 <= 60 || (day && kind != 1)) continue;
            now_event_t e = { "A made-up name that is far too long", at(20 + day, a / 2, a % 2 ? 30 : 0), 0 }; e.end = e.start + b * 1800 + (b % 5 ? 0 : 60 * 28);
            int64_t now = kind == 0 ? e.start - 60 : kind == 1 ? at(19 + day, 20, 0) : e.start + 60;
            if (kind == 0 && a == 0) continue;
            now_event_words_t w; now_event_words(&e, now, &w);
            lv_obj_t *page = flat(lv_screen_active(), 466, 466, 0, 0); event(page, &pl[0], &w, false); lv_obj_update_layout(page);
            lv_obj_t *c = lv_obj_get_child(page, 0), *s = lv_obj_get_child(c, -1); const char *t = lv_label_get_text(s);
            lv_point_t z; lv_text_get_size(&z, t, lv_obj_get_style_text_font(s, 0), 0, 0, LV_COORD_MAX, 0); n++;
            if (z.x > lv_obj_get_width(s) || strstr(t, "...")) { if (bad++ < 5) printf("%d rows, x %d y %d w %d: %s %s, %d of %d; ", rows, pl[0].x, pl[0].y, pl[0].w, w.big, w.less, wide(&inter_medium_22, w.less), (int)lv_obj_get_width(s)); }
            narrow = LV_MIN(narrow, lv_obj_get_width(s) - z.x); if (!strcmp(t, w.less)) less++;
            if (rows == 3 && kind == 1 && day == 3 && ((a == 25 && b == 47) || (a == 25 && b == 6) || (a == 2 && b == 4))) fprintf(stderr, "%s | %s | %d of %d\n", w.big, t, (int)z.x, (int)lv_obj_get_width(s));
            lv_obj_delete(page);
        }
    }
    fprintf(stderr, "%d rows, %d with the short words, least room left %d px\n", n, less, narrow);
    printf("%d cut", bad); return 0;
}
"""


SHARED = r"""
#include "lvgl.h"
#include "now_logic.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
LV_FONT_DECLARE(inter_semibold_29); LV_FONT_DECLARE(inter_semibold_26); LV_FONT_DECLARE(inter_semibold_24); LV_FONT_DECLARE(inter_semibold_22); LV_FONT_DECLARE(inter_semibold_20); LV_FONT_DECLARE(inter_medium_22); LV_FONT_DECLARE(inter_semibold_17); LV_FONT_DECLARE(inter_regular_17); LV_FONT_DECLARE(oswald_58_time); LV_FONT_DECLARE(oswald_74_time); LV_FONT_DECLARE(oswald_54_time); LV_FONT_DECLARE(oswald_38_time);
#define EVENT_COL 0xCF4236
#define TILE 48
enum { T_ALERT, T_EVENT };
typedef struct { char title[64], sub[164]; } now_alert_t;
typedef struct { bool event, alert; now_event_words_t e; now_alert_t a; int pic_alert; } model_t;
static int s_al; static lv_obj_t *watch_now_tile(lv_obj_t *c, const now_alert_t *a) { return NULL; }
static lv_obj_t *flat(lv_obj_t *par, int w, int h, int r, uint32_t col) { lv_obj_t *o = lv_obj_create(par); lv_obj_remove_style_all(o); lv_obj_set_size(o, w, h); lv_obj_set_style_radius(o, r, 0); lv_obj_set_style_bg_color(o, lv_color_hex(col), 0); lv_obj_set_style_bg_opa(o, 255, 0); return o; }
static lv_obj_t *row(lv_obj_t *page, const now_place_t *p, int what, void *pic, bool sky) { lv_obj_t *c = flat(page, p->w, p->h, p->r, 0x202428); lv_obj_set_pos(c, p->x, p->y); return c; }
@FUNCS@
static uint16_t fb[466 * 466]; static uint8_t buf[466 * 466 * 2];
static void shown(lv_display_t *d, const lv_area_t *a, uint8_t *p) { int w = lv_area_get_width(a); for (int y = a->y1; y <= a->y2; y++, p += w * 2) memcpy(fb + y * 466 + a->x1, p, w * 2); lv_display_flush_ready(d); }
static int out, lines, dots;
static void look(lv_obj_t *o, lv_obj_t *cell)   /* every letter inside its cell's own round corners */
{
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) look(lv_obj_get_child(o, i), cell);
    if (!lv_obj_check_type(o, &lv_label_class)) return;
    const lv_font_t *f = lv_obj_get_style_text_font(o, 0); const char *t = lv_label_get_text(o); lv_point_t z; lv_text_get_size(&z, t, f, 0, 0, LV_COORD_MAX, 0);
    const float r = lv_obj_get_style_radius(cell, 0), h = lv_obj_get_height(cell); lv_area_t A, B; lv_obj_get_coords(o, &A); lv_obj_get_coords(cell, &B); const int x0 = A.x1 - B.x1, y0 = A.y1 - B.y1;
    for (int k = 0; k < 2; k++) { float y = k ? y0 + z.y - f->base_line : y0 + z.y - f->base_line - f->line_height * .55f, d = y < r ? r - y : y > h - r ? y - (h - r) : 0, in = r - sqrtf(LV_MAX(0, r * r - d * d)); if (x0 < in || x0 + z.x > lv_obj_get_width(cell) - in || y > h - 4) { out++; printf("[%s %d+%d in %.0f] ", t, x0, (int)z.x, in); } }
    printf("%s|", t);
}
int main(int c, char **v)
{
    lv_init(); lv_display_t *d = lv_display_create(466, 466); lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, shown);
    static const char *E[] = { "Swim meet at the made-up pool", "Soccer", "Volleyball championship" }, *A[] = { "Library books are due", "Dentist", "Made-up permission slip is still not signed" };
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
    for (int wx = 0; wx < 2; wx++) for (int i = 0; i < 3; i++) for (int e = 0; e < 2; e++) {
        now_place_t p[NOW_CELLS]; now_rows(TOP_BOTH, wx, BOTTOM_PLAYING, p); model_t m = { .event = true, .alert = true };
        snprintf(m.e.title, sizeof m.e.title, "%s", E[i]); snprintf(m.e.big, sizeof m.e.big, e ? "12:30" : "4"); m.e.ends = e; snprintf(m.a.title, sizeof m.a.title, "%s", A[i]); snprintf(m.a.sub, sizeof m.a.sub, "A made-up alert with words");
        lv_obj_clean(lv_screen_active()); top(lv_screen_active(), p, &m); lv_obj_update_layout(lv_screen_active());
        for (int k = 0; k < 2; k++) { lv_obj_t *cell = lv_obj_get_child(lv_screen_active(), k); look(cell, cell); printf(" / "); } printf("\n");
        if (c > 1 && *v[1]) { lv_obj_invalidate(lv_screen_active()); lv_refr_now(NULL); char q[300]; snprintf(q, sizeof q, "%s/s%d%d%d.565", v[1], wx, i, e); FILE *f = fopen(q, "wb"); fwrite(fb, 1, sizeof fb, f); fclose(f); }
    }
    printf("%d outside\n", out); return 0;
}
"""


INTER = [FW / f"inter_{f}.c" for f in ("semibold_29", "semibold_26", "semibold_24", "semibold_20", "medium_22")]


def one_liners(src):
    return "\n".join(['#include "now_pic.h"'] + [next(x for x in src.splitlines() if x.startswith(h)) for h in ("static size_t back(const char",)])


def lines_fn(src, *more):   # what draws a cell's words
    import lvgl_host as H
    say = src[src.index("#define TITLE_STEP 30"):src.index("static void two(lv_obj_t *c,")]
    return "\n".join([one_liners(src)] + [H.func(src, h) for h in ("static lv_obj_t *words(lv_obj_t *par,", "static int wide(const", "static int room(const",
                                               "static size_t whole(const", "static void cut(char *out,")] + [say, H.func(src, "static void two(lv_obj_t *c,")]
                     + [H.func(src, h) for h in more])

HELD = r"""
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "now_logic.h"
#include "forecast_logic.h"
typedef struct { char id[24], title[64], sub[164]; int64_t at; char type[10], source[12]; } now_alert_t;
@FUNCS@
static model_t M(int k, int v)   /* rows by bit: 1 event, 2 alert, 4 weather, 8 music, 16 again; v: which words */
{
    model_t m; memset(&m, 0, sizeof m);
    if ((m.event = k & 1)) snprintf(m.e.title, sizeof m.e.title, "event %d", v);
    if ((m.alert = k & 2)) snprintf(m.a.id, sizeof m.a.id, "a%d", v);
    if ((m.wx = k & 4)) snprintf(m.w.title, sizeof m.w.title, "weather %d", v);
    if ((m.music = k & 8)) { snprintf(m.m_title, sizeof m.m_title, "song %d", v); m.m_art = v + 1; }
    if ((m.again = (k & 16) && !m.music)) { snprintf(m.g_id, sizeof m.g_id, "g%d", v); m.g_art = v + 1; }
    return m;
}
static int rows(const model_t *m, now_place_t *at) { memset(at, 0, NOW_CELLS * sizeof *at); return now_rows(now_top(m->event, m->alert), m->wx, now_bottom(m->music, m->again), at); }
int main(void)
{
    int bad = 0, n = 0;
    for (int a = 0; a < 32; a++) for (int b = 0; b < 32; b++) for (int sw = 0; sw < 8; sw++) for (int st = 0; st < 3; st++) {
        model_t s = M(a, 0), x = M(b, 1); if (s.again) s.b.state = st;
        now_place_t p[NOW_CELLS], q[NOW_CELLS]; int r0 = rows(&s, p); held(&x, &s, sw); int r1 = rows(&x, q); n++;
        if (r0 != r1 || memcmp(p, q, sizeof p) || now_top(s.event, s.alert) != now_top(x.event, x.alert)) bad++;
    }
    model_t s = M(20, 0), x = M(12, 1); int sw = held(&x, &s, 0);                 /* weather and play again: other weather, and it plays */
    printf("%d of %d bad; once: %s, %s, %d", bad, n, x.w.title, x.m_title, sw);
    s = x; x = M(12, 2); sw = held(&x, &s, sw); printf("; twice: %s, %s, %d", x.w.title, x.m_title, sw);
    s = M(16, 0); s.b.state = AGAIN_STARTING; x = M(8, 3); held(&x, &s, SW_BOTTOM); printf("; its tap: %s", x.m_title);
    s = M(1, 0); x = s; snprintf(x.e.sub, sizeof x.e.sub, "5 min left"); held(&x, &s, 7); printf("; %s", x.e.sub); return 0;
}
"""

WX = r"""
#include "lvgl.h"
#include "now_logic.h"
#include "forecast_logic.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
LV_FONT_DECLARE(inter_semibold_29); LV_FONT_DECLARE(inter_semibold_26); LV_FONT_DECLARE(inter_semibold_24); LV_FONT_DECLARE(inter_semibold_20); LV_FONT_DECLARE(inter_medium_22);
#define WX_LAST 25
#define ICON 50
#define WX_RIGHT 16
#define T_WX 0
static struct { int pic_sky; } s_shown = { 1 }; static bool s_sky_want; static int s_sky; static int SHADOWS;
static void ui_backdrop_text_shadow(lv_obj_t *l) { SHADOWS += lv_obj_check_type(l, &lv_label_class); }
static lv_obj_t *weather_icon_white(lv_obj_t *c, const char *k) { lv_obj_t *o = lv_obj_create(c); lv_obj_set_size(o, 50, 50); return o; }
static lv_obj_t *row(lv_obj_t *page, const now_place_t *p, int what, void *pic, bool sky) { lv_obj_t *c = lv_obj_create(page); lv_obj_remove_style_all(c); lv_obj_set_size(c, p->w, p->h); lv_obj_set_pos(c, p->x, p->y); return c; }
@FUNCS@
static int bad, n, dropped, least = 999;
static void one(const char *t, const char *u, const char *mid)
{
    wx_now_t w = { 0 }; snprintf(w.title, sizeof w.title, "%s", t); snprintf(w.sub, sizeof w.sub, "%s", u); snprintf(w.mid, sizeof w.mid, "%s", mid);
    for (int rows = 1; rows <= 3; rows++) {
        now_place_t p[NOW_CELLS]; int k = now_rows(rows > 1 ? TOP_ALERT : TOP_NONE, true, rows > 2 ? BOTTOM_PLAYING : BOTTOM_NONE, p);
        for (int i = 0; i < k; i++) if (p[i].what == NOW_WEATHER) {
            lv_obj_t *pg = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(pg); lv_obj_set_size(pg, 466, 466); SHADOWS = 0; weather(pg, &p[i], &w); lv_obj_update_layout(pg);
            lv_obj_t *c = lv_obj_get_child(pg, 0); int lines = lv_obj_get_child_count(c) - 1, foot = 0;
            if (lines != 1 + !!*u + !!*mid) bad += 1000;
            for (int j = 1; j <= lines; j++) {
                lv_obj_t *l = lv_obj_get_child(c, j); const lv_font_t *f = lv_obj_get_style_text_font(l, 0); const char *s = lv_label_get_text(l);
                int W = wide(f, s), have = lv_obj_get_width(l) - W, X = p[i].x + lv_obj_get_x(l), Y = p[i].y + lv_obj_get_y(l), h = lv_font_get_line_height(f); n++;
                if (have < 0 || strstr(s, "...")) { if (bad++ < 9) printf("%d rows: %s, %d\n", rows, s, have); } if (have < least) least = have;
                for (int q = 0; q < 4; q++) { int gx = X + (q & 1 ? W : 0) - 233, gy = Y + (q & 2 ? h - 5 : 5) - 233; if (gx * gx + gy * gy > 231 * 231) bad += 100; }   /* on the round glass */
                if (lv_obj_get_y(l) < 0 || lv_obj_get_y(l) + h > p[i].h) bad += 10000;
                if (j > 1 && lv_obj_get_y(l) - foot < 24) bad += 100000;
                foot = lv_obj_get_y(l);
                if (j == lines && *u && strcmp(s, u)) dropped++;
            }
            if (SHADOWS != lines) bad += 1000000;
            lv_obj_delete(pg);
        }
    }
}
int main(void)
{
    lv_init(); lv_display_create(466, 466);
    static const char *SAY[] = { "Cloudy", "Sunny", "Partly cloudy", "Foggy", "Drizzle", "Rainy", "Heavy rain", "Sleet", "Snowy", "Stormy", "Windy" };
    static const int T[] = { 5, 48, 108, -12 };
    char t[64], u[64], m[64];
    for (int hl = 0; hl < 2; hl++) for (int k = 0; k < 4; k++) {
        m[0] = 0; if (hl) snprintf(m, sizeof m, "High %d\xC2\xB0, low %d\xC2\xB0", T[k], T[k]);
        for (int i = 0; i < 11; i++) {
            snprintf(t, sizeof t, "%s tomorrow", i == 2 ? "Some sun" : SAY[i]); snprintf(u, sizeof u, "Tonight %d\xC2\xB0", T[k]); one(t, u, m); one(t, "", m);
            snprintf(u, sizeof u, "%s tomorrow, %d\xC2\xB0", SAY[i], T[k]);
            for (int h = 0; h < 24; h++) for (int s = 0; s < 4; s++) { snprintf(t, sizeof t, "%s%s at %d %s", s & 1 ? "Snow" : "Rain", s & 2 ? " stops" : "", h % 12 ? h % 12 : 12, h < 12 ? "AM" : "PM"); one(t, u, m); }
        }
        snprintf(u, sizeof u, "Cold tonight, %d\xC2\xB0", T[k]); one("Rain all night", u, m); one("Snow all night", u, m); one("Dry today", u, m);
    }
    fprintf(stderr, "%d lines, %d without their degrees, least room %d px\n", n, dropped, least);
    printf("%d cut", bad); return 0;
}
"""


LINES = r"""
#include "lvgl.h"
#include "now_logic.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
LV_FONT_DECLARE(inter_semibold_29); LV_FONT_DECLARE(inter_semibold_26); LV_FONT_DECLARE(inter_semibold_24); LV_FONT_DECLARE(inter_semibold_20); LV_FONT_DECLARE(inter_medium_22); LV_FONT_DECLARE(inter_semibold_17);
@FUNCS@
static lv_obj_t *box(lv_obj_t *p, int x, int y, int w, int h) { lv_obj_t *o = lv_obj_create(p); lv_obj_remove_style_all(o); lv_obj_set_pos(o, x, y); lv_obj_set_size(o, w, h); return o; }
static int wrong;
static void say(int cells, int row, int x, const char *title, const char *sub, bool ends)
{
    now_place_t p[NOW_CELLS]; now_rows(TOP_EVENT, cells > 3, BOTTOM_PLAYING, p);
    lv_obj_t *c = box(lv_screen_active(), p[row].x, p[row].y, p[row].w, p[row].h);
    const say_t *st = row ? &SONG : cells > 3 ? &LOW : &FAT;   /* (a row under the first: the music card) */
    two(c, &p[row], x, row ? 76 : 20, st, title, sub, "", ends); lv_obj_update_layout(c);
    int top = p[row].h, foot = 0;
    for (int i = 0; i < (int)lv_obj_get_child_count(c); i++) {
        lv_obj_t *l = lv_obj_get_child(c, i); const lv_font_t *f = lv_obj_get_style_text_font(l, 0); const char *t = lv_label_get_text(l);
        printf("%s%s%s", i ? "|" : "", f == st->one ? "" : f == st->two ? "2:" : "~", t);
        int X = lv_obj_get_x(l), Y = lv_obj_get_y(l), W = wide(f, t); top = LV_MIN(top, Y); foot = LV_MAX(foot, Y + lv_font_get_line_height(f));
        if (X < x || W > lv_obj_get_width(l) || Y < 0 || Y + lv_font_get_line_height(f) > p[row].h) wrong++;                       /* never on what's left of it, nor out of its row */
        for (int k = 0; k < 2; k++) { int gx = p[row].x + X + (k ? W : 0) - 233, gy = p[row].y + Y + (p[row].y + Y > 233 ? lv_font_get_line_height(f) - 6 : 6) - 233; if (gx * gx + gy * gy > 233 * 233) wrong += 100; }   /* on the glass */
        if (i && Y - lv_obj_get_y(lv_obj_get_child(c, i - 1)) < (st != &FAT ? 23 : 29)) wrong += 10000;
    }
    if (abs(top - (p[row].h - foot)) > 5) wrong += 1000;                                                       /* in the middle of it */
    printf("\n"); lv_obj_delete(c);
}
int main(void)
{
    lv_init(); lv_display_create(466, 466);
    for (int k = 3; k <= 4; k++) {
    say(k, 0, 120, "Soccer", "4 h left", true); say(k, 0, 120, "Soccer practice at the park", "4 h left", false); say(k, 0, 120, "Swim meet at the community pool", "4 h left", true);
    say(k, k > 3 ? 2 : 1, 118, "A Song With a Name That Runs On and On and Then Some More", "Kitchen + 2", false); say(k, k > 3 ? 2 : 1, 118, "Supercalifragilisticexpialidocious", "Kitchen", false);
    say(k, 0, 120, "Supercalifragilisticexpialidocious", "", true); say(k, k > 3 ? 2 : 1, 118, "Une promenade d\xC3\xA9t\xC3\xA9 \xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9", "Kitchen", false);
    }
    printf("%d wrong", wrong); return 0;
}
"""


class Rows(unittest.TestCase):
    def test_long_names_go_on_two_lines(self):   # 29 Dec
        import lvgl_host as H
        if not H.available():
            self.skipTest("no LVGL here")
        src = (FW / "now.c").read_text()
        self.assertIn("#define TITLE_STEP 30", src)
        fn = lines_fn(src) + next(x for x in src.splitlines() if x.startswith("static const say_t SONG"))
        self.maxDiff = None
        got = H.run(LINES.replace("@FUNCS@", fn), FW / "now_logic.c", *INTER, FW / "inter_semibold_17.c")
        self.assertEqual(got.splitlines(), [
            "Soccer ends|~4 h left", "2:Soccer practice at|2:the park|~4 h left", "2:Swim meet at the|2:community pool ends|~4 h left",
            "2:A Song With a|2:Name That Run...|~Kitchen + 2", "2:Supercalifragilis...|~Kitchen", "2:Supercalifragilistic...|2:ends",
            "2:Une promenade|2:d\u00e9t\u00e9 " + "\u00e9" * 9 + "...|~Kitchen",
            # all three rows: narrower ones
            "Soccer ends|~4 h left", "2:Soccer practice at|2:the park|~4 h left", "2:Swim meet at the|2:community... ends|~4 h left",
            "2:A Song With a|2:Name That R...|~Kitchen + 2", "2:Supercalifra...|~Kitchen", "2:Supercalifragilist...|2:ends",
            "2:Une|2:promenade...|~Kitchen", "0 wrong"])

    def test_no_row_comes_goes_or_moves_while_it_is_up(self):   # 29 Dec
        src = (FW / "now.c").read_text()
        a, b = src.index("enum { SW_TOP"), src.index("bool now_changed(void)")
        fn = src[src.index("typedef struct {   // all it shows"):src.index("static model_t s_shown")] + src[a:b]
        with tempfile.TemporaryDirectory() as d:
            c = Path(d) / "h.c"
            c.write_text(HELD.replace("@FUNCS@", fn))
            subprocess.run(["cc", "-w", "-I", str(FW), "-o", d + "/h", str(c), str(FW / "now_logic.c")], check=True)
            self.assertEqual(subprocess.run([d + "/h"], capture_output=True, text=True, check=True).stdout,
                             "0 of 24576 bad; once: weather 1, song 1, 6; twice: weather 1, song 1, 6; its tap: song 3; 5 min left")

    def test_every_weather_line_fits(self):   # "Rain stops at 11 ..." on Puffs, 29 Dec
        import lvgl_host as H
        if not H.available():
            self.skipTest("no LVGL here")
        src = (FW / "now.c").read_text()
        self.assertIn("#define WX_RIGHT    16", src)
        self.assertIn("#define WX_LAST     25", src)
        fn = lines_fn(src, "static void weather(lv_obj_t *page,")
        self.assertEqual(H.run(WX.replace("@FUNCS@", fn), FW / "now_logic.c", *INTER), "0 cut")

    def test_the_end_time_is_never_cut(self):   # 29 Dec, on Puffs: "Tomorrow, until ..."
        import lvgl_host as H
        if not H.available():
            self.skipTest("no LVGL here")
        src = (FW / "now.c").read_text()
        fn = lines_fn(src, "static void event(lv_obj_t *page,")
        fonts = INTER + [FW / f"{f}.c" for f in ("inter_semibold_17", "oswald_38_time", "oswald_54_time", "oswald_58_time", "oswald_74_time")]
        self.assertEqual(H.run(ENDS.replace("@FUNCS@", fn), FW / "now_logic.c", *fonts), "0 cut")

    def test_event_and_alert_sharing_a_row_take_two_lines(self):   # 30 Dec: both were cut short
        import os
        import lvgl_host as H
        if not H.available():
            self.skipTest("no LVGL here")
        src = (FW / "now.c").read_text()
        fn = lines_fn(src, "static void event(lv_obj_t *page,", "static void top(lv_obj_t *page,")
        fonts = INTER + [FW / f"{f}.c" for f in ("inter_semibold_22", "inter_semibold_17", "inter_regular_17", "oswald_38_time", "oswald_54_time", "oswald_58_time", "oswald_74_time")]
        got = H.run(SHARED.replace("@FUNCS@", fn), FW / "now_logic.c", *fonts, args=[os.environ.get("SHARED_OUT", "")]).splitlines()
        if os.environ.get("SHARED_OUT"):
            print("\n".join(got))
        self.assertEqual(got[-1], "0 outside")
        for line in got[:-1]:
            ev, al = [[w for w in x.strip().split("|") if w] for x in line.split(" / ")[:2]]
            self.assertNotIn("...", ev[1] if len(ev) > 2 and " " in ev[1] else "", line)       # cut only after the second line
            self.assertNotIn("...", al[0], line)
        self.assertEqual({len(x.split(" / ")[1].split("|")) for x in got[:-1] if "Library" in x}, {4})   # two lines, and what's under them, in both heights

    def test_three_rows_each_has_its_picture(self):   # 29 Dec, on Puffs: a row narrower than its picture was drawn without it
        import lvgl_host as H
        if not H.available():
            self.skipTest("no LVGL here")
        src = (FW / "now.c").read_text()
        fn = "\n".join(H.func(src, h) for h in ("static void pic_free(pic_t *p)", "static void pic_set(pic_t *p,", "static lv_obj_t *flat(lv_obj_t *par,", "static lv_obj_t *row(lv_obj_t *page,"))
        self.assertEqual(H.run(ROWS.replace("@FUNCS@", one_liners(src) + "\n" + fn), FW / "now_logic.c"), "2 FFFF/F800:104 FFFF/07E0:104; 3 FFFF/F800:104 FFFF/07E0:104 FFFF/001F:104; ")


if __name__ == "__main__":
    unittest.main()
