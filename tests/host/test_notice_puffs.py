"""Puffs notices a last day, a first day and a clash itself, the Mac off (31 Dec). The rules in notice_logic.c give what
the Mac's puffs_notice.py gives, checked against it here with thousands of made-up calendars. Everything made up."""
import ctypes as C
import datetime as dt
import os
import pathlib
import random
import re
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path[:0] = [str(ROOT / "tests" / "host"), str(ROOT / "companion")]
import puffs_notice as mac  # noqa: E402
from test_nest import cjson  # noqa: E402

read = lambda n: (FW / n).read_text()  # noqa: E731
NOW = dt.datetime(2026, 1, 8, 9, 0)    # a Thursday
MIDNIGHT = NOW.replace(hour=0, minute=0)


class Run(C.Structure):
    _fields_ = [("key", C.c_uint32), ("on", C.c_uint32)]


class Near(C.Structure):
    _fields_ = [("start", C.c_int64), ("end", C.c_int64), ("key", C.c_uint32), ("allday", C.c_bool), ("seen", C.c_bool), ("title", C.c_char * 64), ("area", C.c_char * 48)]


class Days(C.Structure):
    _fields_ = [("at", C.c_int64), ("today", C.c_int32), ("runs_n", C.c_int32), ("near_n", C.c_int32), ("full", C.c_bool), ("runs", Run * 200), ("near", Near * 16)]


class Out(C.Structure):
    _fields_ = [("day", C.c_int32), ("frm", C.c_char * 6), ("area", C.c_char * 48), ("plan", C.c_int), ("tomorrow", C.c_bool), ("id", C.c_uint32)]


def day(n, h=0, m=0):   # n days from today
    return MIDNIGHT + dt.timedelta(days=n, hours=h, minutes=m)


class Notice(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = cjson()
        if not d:
            raise unittest.SkipTest("ESP-IDF's cJSON isn't on this computer")
        cls.tz = os.environ.get("TZ")
        os.environ["TZ"] = "America/Los_Angeles"
        time.tzset()
        so = pathlib.Path(tempfile.mkdtemp()) / "n.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-g", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined,address" if sys.platform != "darwin" else "-fsanitize=undefined",
                        "-fno-sanitize-recover=undefined", f"-I{d}", "-o", str(so), str(FW / "notice_logic.c"), str(FW / "mycal_logic.c"),
                        str(FW / "mailcal_logic.c"), str(d / "cJSON.c")], check=True)
        cls.l = C.CDLL(str(so))
        cls.l.nt_out.restype = cls.l.nt_due.restype = C.c_bool
        cls.l.nt_words.argtypes = [C.c_void_p, C.c_int64, C.c_char_p, C.c_size_t]
        cls.l.nt_out.argtypes = [C.c_void_p, C.c_int64, C.c_void_p]
        cls.l.nt_due.argtypes = [C.c_void_p, C.c_int64, C.c_bool]
        cls.l.nt_add.argtypes = [C.c_void_p, C.c_char_p, C.c_char_p, C.c_int64, C.c_int64, C.c_bool]

    @classmethod
    def tearDownClass(cls):
        os.environ.pop("TZ", None) if cls.tz is None else os.environ.__setitem__("TZ", cls.tz)
        time.tzset()

    def days(self, *events, now=NOW):   # (title, start, end[, all day[, where]])
        d = Days()
        self.l.nt_start(C.byref(d), C.c_int64(int(now.timestamp())))
        for e in events:
            title, a, b, whole, where = (*e, *(False, "")[len(e) - 3:])
            self.l.nt_add(C.byref(d), title.encode(), where.encode(), int(a.timestamp()), int(b.timestamp()), whole)
        d.at = int(now.timestamp())
        return d

    def words(self, d, now=NOW, room=1200):
        b = C.create_string_buffer(room)
        self.l.nt_words(C.byref(d), int(now.timestamp()), b, room)
        return b.value.decode()

    def on(self, title, *ns, h=13, long=3, where=""):
        return [(title, day(n, h, 30), day(n, h + long, 30), False, where) for n in ns]

    # ---- what the Mac's tests ask, asked of Puffs
    def test_the_last_day_of_a_run(self):
        self.assertEqual(self.words(self.days(*self.on("Knot Tying", -3, -2, -1), *self.on("knot  tying", 0))),
                         ' Worth noticing (worked out from the calendar, certain; end your answer on it): "knot tying": today is the last one. '
                         'It was also on Monday, Tuesday and Wednesday, and the calendar has none in the next 14 days.')

    def test_nothing_when_it_goes_on_or_is_a_one_off(self):
        for ns in ((-2, -1, 0, 1, 4), (-2, -1, 0, 12), (0,), (-7, 0), (-1, 0), (-3, 0)):
            self.assertEqual(self.words(self.days(*self.on("Knots", *ns))), "", ns)

    def test_the_first_day_and_tomorrow(self):
        self.assertIn('"Knots": today is the first one', self.words(self.days(*self.on("Knots", 0, 1, 4))))
        self.assertIn('"Knots": tomorrow is the last one. It was also on Wednesday and Thursday,', self.words(self.days(*self.on("Knots", -1, 0, 1))))

    def test_over_several_days_and_two_at_once(self):
        self.assertIn('"Trip": today is the last of its 4 days.', self.words(self.days(("Trip", day(-3), day(1), True))))
        self.assertIn('"Trip": today is the first of its 3 days.', self.words(self.days(("Trip", day(0), day(3), True))))
        self.assertEqual(self.words(self.days(("Party", day(0, 20), day(1, 1)))), "")
        self.assertIn('"Choir" and "Dentist" overlap today.', self.words(self.days(("Choir", day(0, 10), day(0, 11)), ("Dentist", day(0, 10, 30), day(0, 11, 30)), ("Lunch", day(0, 11, 30), day(0, 12)))))

    def test_not_certain_says_nothing(self):
        d = self.days(*self.on("Knots", -2, -1, 0))
        self.assertIn("last one", self.words(d))
        self.assertEqual(self.words(d, NOW + dt.timedelta(days=1)), "")          # read yesterday
        self.l.nt_unsure(C.byref(d), b"knots")
        self.assertEqual(self.words(d), "")                                       # it repeats, on days that weren't told
        d = self.days(*self.on("Knots", -2, -1, 0), *[(f"E{i}", day(-3, 9), day(-3, 10)) for i in range(220)])
        self.assertTrue(d.full)
        self.assertEqual(self.words(d), "")                                       # not everything fitted
        self.assertEqual(self.words(Days()), "")

    def test_a_fresh_reading_wins(self):
        d = self.days(*self.on("Knots", -2, -1, 0))
        a, b = int(day(0).timestamp()), int(day(5).timestamp())
        self.l.nt_look(C.byref(d))
        for t, x, y, w, p in self.on("Knots", 0, 4):                              # one was added since
            self.l.nt_add(C.byref(d), t.encode(), b"", int(x.timestamp()), int(y.timestamp()), w)
        self.l.nt_looked(C.byref(d), C.c_int64(a), C.c_int64(b))
        self.assertEqual(self.words(d), "")
        d = self.days(*self.on("Knots", -2, -1, 0))
        self.l.nt_look(C.byref(d))
        self.l.nt_looked(C.byref(d), C.c_int64(a), C.c_int64(b))                  # today's was called off
        self.assertEqual(self.words(d), "")

    def test_the_same_as_the_mac(self):   # any calendar: the same lines, in the same order
        r, some = random.Random(7), 0
        for k in range(3000):
            now = NOW + dt.timedelta(days=r.randrange(7))
            base = now.replace(hour=0)
            events = []
            for t in ("Knots", "Choir practice", "Swim")[: r.randint(1, 3)]:
                kind = r.random()
                if kind < 0.7:
                    lo, hi = sorted((r.randint(-14, 15), r.randint(-14, 15)))
                    if r.random() < 0.6: lo, hi = (r.randint(-6, 0), r.choice((0, 1))) if r.random() < 0.5 else (r.choice((0, 1)), r.randint(1, 6))
                    ns = [n for n in range(lo, hi + 1) if (base + dt.timedelta(days=n)).weekday() < 5 or r.random() < 0.2]
                    h = r.randint(8, 18)
                    events += [(t, base + dt.timedelta(days=n, hours=h), base + dt.timedelta(days=n, hours=h + r.randint(1, 3))) for n in ns if r.random() < 0.95]
                else:
                    a = r.randint(-4, 2)
                    events.append((t, base + dt.timedelta(days=a), base + dt.timedelta(days=a + r.randint(1, 5)), True))
            events.sort(key=lambda e: e[1])                                        # as the Mac's list comes
            rows, past = [], {}
            for e in events:
                whole = len(e) > 3
                a, b = e[1], e[2] - dt.timedelta(seconds=1) if whole else e[2]
                if b >= base and a < base + dt.timedelta(days=16):
                    rows.append(f"{a:%Y-%m-%dT%H:%M:%S}-08:00\t{b:%Y-%m-%dT%H:%M:%S}-08:00\t{int(whole)}\tHome\t{e[0]}")
                if -14 <= (a.date() - base.date()).days <= 15:
                    past.setdefault(mac.key(e[0]), {"days": set(), "area": ""})["days"].add(a.date())
            want = mac.facts(rows, past, now)
            got = self.words(self.days(*events, now=now), now)
            lines = lambda s, head, sep: [x for x in s[len(head):].split(sep) if x]  # noqa: E731
            mine = [" ".join(x.split()) for x in re.split(r"(?<=\.) (?=\")", got[got.index("):") + 2:])] if got else []
            theirs = lines(want, mac.HEAD, "\n")
            some += bool(theirs)
            self.assertEqual(mine, theirs, (k, now, events))
        self.assertGreater(some, 600)

    def test_only_the_town(self):
        for w, want in {"12 Elm Rd N, Exampleton, XY 00000": "00000", "12 Elm Rd Exampleton, XY 00000": "00000", "Nana's House Exampleton, XY 00000": "00000", "St Paul, MN 55101": "55101",
                        "Hall\n12 Elm Rd\nExampleton, XY 00000\nUnited States": "00000", "7 Hill St., Exampleton, XY 00000-1234": "00000", "Upstairs": "", "": "",
                        # no ZIP: nothing (home's town is asked for then). A name before or after a comma looks just like a town
                        "Exampleton, XY": "", "12 Elm Rd, Exampleton, XY": "", "Hall, Nana Sample, XY": "", "Hall, Nana Exampleton, XY": "", "Hall, Nana Gala, XY": "",
                        "Exampleton, XY 000001": "", "Exampleton, XY 00000a": "", "Exampleton, XY 00000, Barn, XY 00001": "00001", "Exampleton, XY 00000, Barn, XY": "00000"}.items():
            b = C.create_string_buffer(48)
            self.l.nt_area(b, C.c_size_t(48), w.encode())
            self.assertEqual((b.value.decode(), mac.area_of(w)), (want, want), w)

    # ---- what is worth going out after
    def out(self, *events, now=NOW):
        o = Out()
        return o if self.l.nt_out(C.byref(self.days(*events, now=now)), int(now.timestamp()), C.byref(o)) else None

    def test_out(self):
        o = self.out(*self.on("Knot tying", -2, -1, 0, where="12 Elm Rd, Exampleton, XY 00000"))
        self.assertEqual((o.frm, o.area, o.plan, o.tomorrow), (b"16:30", b"00000", 1, False))
        self.assertEqual([self.out(*self.on(t, -1, 0, 1)).plan for t in ("Day camp", "Date night", "Book club", "Conference", "Pottery")], [1, 2, 2, 2, 1])      # (the new words held: PLAN_NEW_WORDS)
        for t in ("Work", "Sales meetings", "Physio", "Chemotherapy", "Dr Example", "Stand-up", "Parking"):
            self.assertIsNone(self.out(*self.on(t, -2, -1, 0)), t)
        self.assertIsNotNone(self.out(*self.on("Workshop", -2, -1, 0)))            # whole words
        self.assertIsNone(self.out(*self.on("Knots", -2, -1, 0, h=19)))            # over at 10:30 PM
        self.assertEqual(self.out(("Trip", day(-3), day(1), True)).frm, b"16:00")
        self.assertEqual(self.out(*self.on("Knots", -2, -1, 0)).id, self.out(*self.on("knots", -2, -1, 0)).id)
        self.assertNotEqual(self.out(*self.on("Knots", -2, -1, 0)).id, self.out(*self.on("Knots", -2, -1, 0, h=12)).id)

    # ---- the calendar's answer
    def test_from_the_calendars_answer(self):
        c, d = C.create_string_buffer(64 * 1024), Days()
        self.l.nt_start(C.byref(d), C.c_int64(int(NOW.timestamp())))
        a, b = C.c_int64(), C.c_int64()
        self.l.nt_range(C.c_int64(int(NOW.timestamp())), C.byref(a), C.byref(b))
        self.assertEqual((dt.datetime.fromtimestamp(a.value), dt.datetime.fromtimestamp(b.value)), (day(-14), day(16)))
        self.l.mc_cal_start(c, a, b)
        self.l.mc_cal_days(c, C.byref(d))
        ev = "".join(f"BEGIN:VEVENT\r\nSUMMARY:Knots\\, tied\r\nDTSTART;TZID=America/Los_Angeles:202601{n:02d}T133000\r\nDURATION:PT3H\r\nRECURRENCE-ID:202601{n:02d}T213000Z\r\n"
                     f"LOCATION:{'A very long name of a hall ' * 4}\\n12 Elm Rd\\nExampleton\\, XY 00000\r\nEND:VEVENT\r\n" for n in (5, 6, 7, 8))
        ev += "BEGIN:VEVENT\r\nSUMMARY:Knots\\, tied\r\nDTSTART:20260109T213000Z\r\nSTATUS:CANCELLED\r\nEND:VEVENT\r\n"
        x = f"<d:response><c:calendar-data>BEGIN:VCALENDAR\r\n{ev}END:VCALENDAR\r\n</c:calendar-data></d:response>\r\n".encode()
        for i in range(0, len(x), 77):
            self.l.mc_cal_feed(c, x[i:i + 77], len(x[i:i + 77]))
        self.l.mc_cal_end(c)
        d.at = int(NOW.timestamp())
        self.assertIn('"Knots, tied": today is the last one.', self.words(d))
        self.assertEqual(d.near[0].area, b"00000")                  # past the 63 letters an ordinary look keeps

    def test_room(self):
        d = self.days(*[e for t in "ABCDEF" for e in self.on(t * 80, -2, -1, 0)])
        for room in (1, 60, 300, 700, 1200):
            w = self.words(d, room=room)
            self.assertTrue(w == "" or w.endswith("."), room)

    def test_when(self):
        d, t = self.days(), int(NOW.timestamp())
        due = lambda at, changed=False: self.l.nt_due(C.byref(d), at, changed)     # noqa: E731
        self.assertFalse(due(t + 3600))
        self.assertTrue(due(t + 3600, True))
        self.assertTrue(due(t + 6 * 3600))
        self.assertTrue(due(int(day(1, 0, 1).timestamp())))
        self.assertTrue(self.l.nt_due(C.byref(Days()), t, False))

    def test_the_harness_reads_puffs_own_line(self):   # the format in the C, filled in
        sys.path.insert(0, str(ROOT / "tools" / "harness"))
        import on_puffs
        f = re.search(r'"(calendar: %d days read[^"]*)"', read("mycal.c")).group(1).replace("%u", "%d")
        line = f % (30, 84, "", 1, 1, 5210, 63, 1400)
        self.assertEqual(on_puffs.report(line), (["days: read 1 times, last 30 days, 84 titles, 1 worth noticing (1 a last day), 5.2 s, 63/1400 KB free",
                                                  "talks: 0 calendar answers on Puffs, 0 with something noticed", "place cards: 0 after the words, 0 as they spoke"], True))
        said = re.search(r'"(mail: calendar, [^"]*)"', read("mailcal.c")).group(1) % (6, 6, 9, 0, 1, " and its place", 207, 2900)
        self.assertIn("1 with something noticed", on_puffs.report(line + "\n" + said)[0][1])
        self.assertFalse(on_puffs.report(f % (30, 84, "", 1, 1, 5210, 19, 1400))[1])
        self.assertFalse(on_puffs.report("")[1])

    def test_in_the_build_and_quiet(self):
        m, t = read("mailcal.c"), read("mycal.c")
        self.assertIn('"notice_logic.c"', read("CMakeLists.txt"))
        self.assertIn("noticed = nt_words(d, now, more, NT_WORDS_MAX)", m)          # in the calendar's answer
        for w in ("app_screen_dark() || !app_on_battery()", "DAYS_PSRAM", "!quiet() || !chore_begin()", "RAM_FREE   (40 * 1024)", "DAYS_PSRAM (300 * 1024)"):
            self.assertIn(w, t)
        for line in t.splitlines() + m.splitlines() + read("notice_logic.c").splitlines():
            if "use_log(" in line:
                self.assertFalse([w for w in (".title", "->title", ".area", ".what", ".where") if w in line], line)
        self.assertIn("40 words at most", read("live_tools_logic.h").split("#define LT_HINT")[1])
        self.assertIn("what it says is worth", read("mailcal_logic.h").split("#define MC_HINT")[1])


if __name__ == "__main__":
    unittest.main()
