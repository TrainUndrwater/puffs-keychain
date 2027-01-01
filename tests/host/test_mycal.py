"""Puffs reads long events itself (30 Dec). The rules in mycal_logic.c
(the Mac had them first; what it said of these is kept here), and Fastmail's answer read by mailcal_logic.c. Everything made up."""
import ctypes as C
import datetime as dt
import os
import pathlib
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path.insert(0, str(ROOT / "tests" / "host"))
from test_nest import cjson  # noqa: E402

read = lambda n: (FW / n).read_text()  # noqa: E731


class Raw(C.Structure):
    _fields_ = [("start", C.c_int64), ("end", C.c_int64), ("title", C.c_char * 96), ("where", C.c_char * 300), ("notes", C.c_char * 2400)]


class Ev(C.Structure):
    _fields_ = [("start", C.c_int64), ("end", C.c_int64), ("title", C.c_char * 64), ("place", C.c_char * 64), ("street", C.c_char * 64),
                ("notes", C.c_char * 256), ("ask", C.c_char * 212)]


WHERE = [   # the calendar's words, then the place and the street line shown
    ('', '', ''),
    ('Room 4', 'Room 4', ''),
    ('Conference Room B', 'Conference Room B', ''),
    ('Zoom', '', ''),
    ('TBD', '', ''),
    ('to be determined', '', ''),
    ('Microsoft Teams Meeting', '', ''),
    ('https://us02web.zoom.example/j/123456', '', ''),
    ('Sample Field House, 1200 Sample St, Springfield, IL 62000, United States', 'Sample Field House', '1200 Sample St'),
    ('1200 Sample St\nSpringfield, IL 62000\nUnited States', '1200 Sample St', ''),
    ('Maple Park', 'Maple Park', ''),
    ('Maple Park, Springfield', 'Maple Park', ''),
    ('Lakeview Community Center', 'Lakeview Community Center', ''),
    ('12B Oak Lane, Springfield IL 62000', '12B Oak Lane', ''),
    ('Field #2', 'Field #2', ''),
    ('Gate A12', 'Gate A12', ''),
    ('Sample Dental, 400 N Example Ave, Suite 210, Springfield, IL', 'Sample Dental', '400 N Example Ave'),
    ('The Old Mill – Upper Hall', 'The Old Mill - Upper Hall', ''),
    ('Meet', '', ''),
    ('Phone call', '', ''),
    ('Online', '', ''),
    ('Sample Pool, 85 Main Street, Rivertown, IL 62001, USA', 'Sample Pool', '85 Main Street, Rivertown'),
    ('4100-4120 Third Avenue South, Springfield', '4100-4120 Third Avenue South', ''),
    ('Cafe Example, Rivertown', 'Cafe Example', 'Rivertown'),
]
NOTES = [   # as they come, and as shown
    ('', ''),
    ('Bring water and a towel.', 'Bring water and a towel.'),
    ('Bring water\nand a towel\n\nPark behind the building!', 'Bring water. and a towel. Park behind the building!'),
    ('Join Zoom Meeting\nhttps://zoom.example/j/1\nMeeting ID: 123 456\n\nBring the forms', 'Bring the forms'),
    ('<p>Bring <b>snacks</b></p><p>Ask for Sam &amp; Lee</p><style>p{x:y}</style>', 'Bring snacks. Ask for Sam & Lee'),
    ('Map: https://maps.example.com/abc', ''),
    ('See www.example.com/info for the plan of the day', 'See for the plan of the day'),
    ('-----------\nReal words here\n===========', 'Real words here'),
    ('+1 206 555 0100\nUse the side door', 'Use the side door'),
    ("word " * 100, "word " * 46 + "word..."),
    ('Slides (https://x.example/y) are ready for all', 'Slides ( are ready for all'),
    ('one,\ntwo;\nthree', 'one, two; three'),
    ('────────────\nHello there everyone', 'Hello there everyone'),
    ('example.com/form is due today at noon sharp', 'is due today at noon sharp'),
]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = cjson()
        if not d:
            raise unittest.SkipTest("ESP-IDF's cJSON isn't on this computer")
        cls.tz = os.environ.get("TZ")
        os.environ["TZ"] = "America/Los_Angeles"
        time.tzset()
        so = pathlib.Path(tempfile.mkdtemp()) / "m.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-g", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=undefined", f"-I{d}", "-o",
                        str(so), str(FW / "mycal_logic.c"), str(FW / "mailcal_logic.c"), str(FW / "notice_logic.c"), str(d / "cJSON.c")], check=True)
        cls.l = C.CDLL(str(so))
        cls.l.mcl_where.restype = cls.l.mcl_due.restype = cls.l.mcl_wanted.restype = C.c_bool
        cls.l.mcl_due.argtypes = [C.c_int64] * 3 + [C.c_bool]
        cls.l.mc_cal_longs_n.argtypes = [C.c_void_p]

    @classmethod
    def tearDownClass(cls):
        os.environ.pop("TZ", None) if cls.tz is None else os.environ.__setitem__("TZ", cls.tz)
        time.tzset()

    def event(self, city="Springfield", **raw):
        r, e = Raw(**{k: v.encode() if isinstance(v, str) else v for k, v in raw.items()}), Ev()
        self.l.mcl_event(C.byref(e), C.byref(r), city.encode())
        return e

    def test_places_as_the_mac_had_them(self):
        for w, place, street in WHERE:
            e = self.event(title="T", where=w)
            self.assertEqual((e.place.decode(), e.street.decode()), (place, street), w)

    def test_notes_as_the_mac_had_them(self):
        for t, shown in NOTES:
            self.assertEqual(self.event(title="T", notes=t).notes.decode(), shown, t[:40])

    def test_what_a_map_is_asked_for(self):   # an address, or a name that can only be one place: never a guess
        ask = lambda w: self.event(title="T", where=w).ask.decode()  # noqa: E731
        self.assertEqual(ask("Sample Pool, 85 Pike Street, Rivertown, WA 98001, USA"), "85 Pike Street, Rivertown, WA 98001, United States")
        self.assertEqual(ask("85 Pike Street\nRivertown WA 98001"), "85 Pike Street, Rivertown, WA 98001")
        self.assertEqual(ask("400 Example Way N, Rivertown, WA 98001"), "400 Example Way N, Rivertown, WA 98001")
        self.assertEqual(ask("85 Pike Street, Rivertown"), "85 Pike Street, Rivertown")
        self.assertEqual(ask("Lakeview Community Center"), "Lakeview Community Center")
        self.assertEqual(ask("Cafe Example, Rivertown"), "Cafe Example, Rivertown")
        for w in ("Room 4", "Zoom", "TBD", "Maple Park", "https://zoom.example/j/1", "", "Online"):
            self.assertEqual(ask(w), "", w)

    def test_accents_and_lengths(self):
        e = self.event(title="Caf\u00e9 \u201cJos\u00e9\u201d \U0001f600 " + "x" * 60, where="\u00c9cole " + "y" * 200, notes="\u00fc" * 1000)
        self.assertTrue(e.title.startswith(b'Cafe "Jose" x'))
        self.assertEqual(len(e.title), 60)
        self.assertLessEqual(len(e.place), 60)
        self.assertLessEqual(len(e.notes), 240)

    # ---- Fastmail's answer
    def longs(self, *events, now=None, cals=1, chunk=77):
        L = self.l
        now = now or dt.datetime(2026, 12, 30, 9).timestamp()
        c, raw = C.create_string_buffer(64 * 1024), (Raw * 8)()
        a, b = C.c_int64(), C.c_int64()
        L.mc_cal_range(C.c_int64(int(now)), 2, C.byref(a), C.byref(b))
        L.mc_cal_start(c, a, b)
        L.mc_cal_longs(c, raw, 8, C.c_int64(int(now)))
        for part in range(cals):
            x = "".join("<d:response><c:calendar-data>BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\n" + e + "END:VEVENT\r\nEND:VCALENDAR\r\n</c:calendar-data></d:response>\r\n" for e in events).encode()
            for i in range(0, len(x), chunk):
                L.mc_cal_feed(c, x[i:i + chunk], len(x[i:i + chunk]))
            L.mc_cal_end(c)
        return [raw[i] for i in range(L.mc_cal_longs_n(c))]

    @staticmethod
    def one(title="Made up", start="20261230T200000Z", end="20261230T220000Z", more=""):
        return f"SUMMARY:{title}\r\nDTSTART:{start}\r\nDTEND:{end}\r\n{more}"

    def titles(self, *a, **k):
        return [r.title.decode() for r in self.longs(*a, **k)]

    def test_only_long_ones_of_today_and_tomorrow(self):
        o = self.one
        got = self.titles(o("An hour", end="20261230T210000Z"), o("Longer", end="20261230T210100Z"), o("Over", "20261230T090000Z", "20261230T160000Z"),
                          o("On now", "20261230T150000Z", "20261230T190000Z"), o("Tomorrow", "20261231T200000Z", "20261231T230000Z"),
                          o("In two days", "20270101T200000Z", "20270101T230000Z"), o("", ), "SUMMARY:All day\r\nDTSTART;VALUE=DATE:20261230\r\nDTEND;VALUE=DATE:20261231\r\n",
                          o("Cancelled", more="STATUS:CANCELLED\r\n"), "SUMMARY:By length\r\nDTSTART:20261230T230000Z\r\nDURATION:PT1H30M\r\n")
        self.assertEqual(got, ["On now", "Longer", "By length", "Tomorrow"])

    def test_the_same_one_in_two_calendars_shows_once(self):
        self.assertEqual(self.titles(self.one(), cals=2), ["Made up"])
        got = self.longs(self.one(), self.one(more="LOCATION:Maple Park\r\n"))
        self.assertEqual([g.where for g in got], [b"Maple Park"])

    def test_repeats_and_moved_days(self):   # the server writes them out (c:expand): each its own, the moved one where it went
        rid = lambda d: f"RECURRENCE-ID:{d}\r\n"  # noqa: E731
        got = self.longs(self.one(more=rid("20261230T200000Z")), self.one(start="20261231T010000Z", end="20261231T030000Z", more=rid("20261231T200000Z")),
                         self.one("Not written out", more="RRULE:FREQ=WEEKLY\r\n"))
        self.assertEqual([(g.title, g.start) for g in got], [(b"Made up", 1798660800), (b"Made up", 1798678800)])

    def test_zones_and_the_day_the_clocks_change(self):
        got = self.longs("SUMMARY:Local\r\nDTSTART:20261230T120000\r\nDTEND:20261230T140000\r\n")
        self.assertEqual(got[0].start, 1798660800)      # noon here is 20:00 UTC
        now = dt.datetime(2027, 3, 14, 0, 30).timestamp()   # 1:30 to 3:30 AM as the clock says it, an hour in truth
        self.assertEqual(self.titles(self.one("Night", "20270314T093000Z", "20270314T103000Z"), now=now), [])
        self.assertEqual(self.titles(self.one("Night", "20270314T093000Z", "20270314T113000Z"), now=now), ["Night"])

    def test_long_folded_notes_and_lines_kept(self):
        text = "Bring the blue bag\\, please\\nPark in back\\n" + "Join Zoom Meeting\\nhttps://zoom.example/j/1\\n\\n" + "And a towel"
        folded = "DESCRIPTION:" + text
        folded = "\r\n ".join(folded[i:i + 60] for i in range(0, len(folded), 60)) + "\r\n"
        g = self.longs(self.one(more=folded + "LOCATION:Sample Pool\\n85 Main Street\\nRivertown\\, IL\r\n"))[0]
        e = Ev()
        self.l.mcl_event(C.byref(e), C.byref(g), b"")
        self.assertEqual(e.notes, b"Bring the blue bag, please. Park in back. And a towel")
        self.assertEqual((e.place, e.street, e.ask), (b"Sample Pool", b"85 Pike Street, Rivertown", b"85 Pike Street, Rivertown, WA"))

    def test_eight_at_most_the_soonest(self):
        many = [self.one(f"E{i:02d}", f"20261231T{i:02d}0000Z", f"20261231T{i + 3:02d}0000Z") for i in range(15, 3, -1)]
        self.assertEqual(self.titles(*many), [f"E{i:02d}" for i in range(4, 12)])

    def test_what_is_asked(self):
        b = C.create_string_buffer(2000)
        self.l.mc_cal_ask_more(b, C.c_size_t(2000), C.c_int64(1798617600), C.c_int64(1798790400))
        self.assertIn(b'<c:prop name="DESCRIPTION"/>', b.value)
        self.assertIn(b'<c:expand start="20261230T080000Z" end="20270101T080000Z"/>', b.value)
        self.l.mc_cal_ask(b, C.c_size_t(2000), C.c_int64(1798617600), C.c_int64(1798790400))
        self.assertNotIn(b"DESCRIPTION", b.value)      # a talk's calendar: no notes, as before

    def test_in_the_build_and_quiet(self):
        t = read("mycal.c")
        self.assertIn('"mycal.c"', read("CMakeLists.txt"))
        self.assertIn("mycal_tick();", read("main.c"))
        self.assertIn("mycal_long(ev, NOW_EVENTS)", read("now.c"))
        self.assertNotIn('"events"', read("watch.c"))     # the Mac sends none (30 Dec)
        self.assertIn("if (k->end <= now) continue;", t)  # the last good list, but nothing that is over
        self.assertFalse(list((ROOT / "companion").glob("puffs_longevents.py")) + list((ROOT / "companion").glob("puffs_eventcard.py")))
        for w in ("!live_busy()", "!talk_busy()", "!nav_sheet_busy()", "RAM_FREE", "app_idle_ms() < IDLE_MS", "MALLOC_CAP_SPIRAM) != pdPASS"):
            self.assertIn(w, t)
        for line in t.splitlines():                       # no title, place or note in a log line
            if "use_log(" in line:
                self.assertFalse([w for w in ("title", "place", "notes", "street", "where", "ask") if w + "]" in line or "." + w in line or "->" + w in line], line)

    def test_when(self):
        due = self.l.mcl_due
        self.assertTrue(due(10**6, 0, 0, True))
        self.assertFalse(due(10**6, 10**6 - 600, 10**6 - 600, False))
        self.assertTrue(due(10**6, 10**6 - 1200, 10**6 - 1200, False))
        self.assertTrue(due(10**6, 10**6 - 600, 10**6 - 600, True))        # past midnight
        self.assertFalse(due(10**6, 10**6 - 5000, 10**6 - 60, True))       # just failed: not at once again
        self.assertTrue(due(10**6, 10**6 - 5000, 10**6 - 300, False))
        self.assertTrue(due(10**6, 10**7, 10**7, False))                   # the clock was set back


if __name__ == "__main__":
    unittest.main()
