"""A place looked up ahead on Puffs itself, the Mac off (31 Dec): ready_logic.c, with the Mac's rules (companion/puffs_ahead.py Ready).
Everything made up."""
import ctypes as C
import datetime as dt
import json
import os
import pathlib
import re
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path[:0] = [str(ROOT / "tests" / "host"), str(ROOT / "companion"), str(ROOT / "tools" / "harness")]
import puffs_ahead  # noqa: E402
import puffs_live as live  # noqa: E402
from test_nest import cjson  # noqa: E402
from test_notice_puffs import Out  # noqa: E402

read = lambda n: (FW / n).read_text()  # noqa: E731
NOW = dt.datetime(2026, 1, 8, 9, 0)    # a Thursday
NOTHING, ASK_MAC, SEARCH = 0, 1, 2
FULL = {"name": "Blue Teapot", "address": "1 Sample St, Exampleton", "hours": "Open till 8 PM", "until": "20:00", "good": "cinnamon buns",
        "reasons": ["five minutes away", "good for children"]}


class Place(C.Structure):
    _fields_ = [("name", C.c_char * 60), ("addr", C.c_char * 90), ("hours", C.c_char * 40), ("until", C.c_char * 6), ("good", C.c_char * 80),
                ("reason", (C.c_char * 80) * 2), ("near", C.c_bool)]


class Kept(C.Structure):
    _fields_ = [("id", C.c_uint32), ("day", C.c_int32), ("tries", C.c_int32), ("day_of", C.c_int32), ("day_n", C.c_int32), ("month", C.c_int32), ("month_usd", C.c_int32), ("frm", C.c_char * 6),
                ("have", C.c_bool), ("none", C.c_bool), ("mac", C.c_bool), ("drive", C.c_int32), ("p", Place)]


def answer(got, searches=2, status="completed", text=None):
    return json.dumps({"status": status, "output": [{"type": "web_search_call"}] * searches + [{"type": "message", "content": [
        {"type": "output_text", "text": json.dumps(got) if text is None else text}]}],
        "usage": {"input_tokens": 9000, "input_tokens_details": {"cached_tokens": 1000}, "output_tokens": 700}}).encode()


class Ready(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = cjson()
        if not d:
            raise unittest.SkipTest("ESP-IDF's cJSON isn't on this computer")
        cls.tz = os.environ.get("TZ")
        os.environ["TZ"] = "America/Los_Angeles"
        time.tzset()
        so = pathlib.Path(tempfile.mkdtemp()) / "r.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-g", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=undefined", f"-I{d}",
                        "-o", str(so), *(str(FW / f) for f in ("ready_logic.c", "notice_logic.c", "mycal_logic.c", "mailcal_logic.c", "place_logic.c")), str(d / "cJSON.c")], check=True)
        cls.l = l = C.CDLL(str(so))
        for f in ("rd_input", "rd_read", "rd_mac", "rd_good", "rd_card"):
            getattr(l, f).restype = C.c_bool
        l.rd_request.restype, l.rd_tell.restype, l.rd_at.restype = C.c_char_p, C.c_size_t, C.c_int64
        l.rd_next.argtypes = [C.c_void_p, C.c_void_p, C.c_int64, C.c_bool, C.c_bool, C.c_int64, C.c_int64]
        l.rd_input.argtypes = [C.c_char_p, C.c_size_t, C.c_void_p, C.c_char_p, C.c_int64]
        l.rd_request.argtypes = [C.c_char_p, C.c_char_p, C.c_bool]
        l.rd_read.argtypes = [C.c_char_p, C.c_void_p, C.c_int64, C.c_void_p, C.c_void_p]
        l.rd_mac.argtypes = [C.c_char_p, C.c_void_p, C.c_int64, C.c_void_p]
        l.rd_good.argtypes = [C.c_void_p, C.c_void_p, C.c_int64]
        l.rd_tell.argtypes = [C.c_void_p, C.c_bool, C.c_char_p, C.c_size_t]
        l.rd_card.argtypes = [C.c_void_p, C.c_char_p, C.c_size_t]
        l.rd_at.argtypes = [C.c_void_p, C.c_int64]
        l.rd_count.argtypes = [C.c_void_p, C.c_int64]
        l.nt_day.argtypes = [C.c_int64]

    @classmethod
    def tearDownClass(cls):
        os.environ.pop("TZ", None) if cls.tz is None else os.environ.__setitem__("TZ", cls.tz)
        time.tzset()

    def out(self, tomorrow=False, area="Sampleville, XY 00000", frm="15:30", plan=1, id=7):
        return Out(day=self.l.nt_day(int(NOW.timestamp())) + tomorrow, frm=frm.encode(), area=area.encode(), plan=plan, tomorrow=tomorrow, id=id)

    def input(self, o, home=b"Hometown", now=NOW):
        b = C.create_string_buffer(360)
        return b.value.decode() if self.l.rd_input(b, 360, C.byref(o), home, int(now.timestamp())) and b.value else None

    def find(self, got, o=None, now=NOW, **kw):
        p, usd = Place(), C.c_int()
        ok = self.l.rd_read(answer(got, **kw), C.byref(o or self.out()), int(now.timestamp()), C.byref(p), C.byref(usd))
        return (p if ok else None), usd.value

    # ---- the privacy filter
    def test_openai_gets_a_town_a_company_a_day_and_a_time_and_nothing_else(self):
        want = ("One place in or near {}, for {}, for a small celebration, open on {} for at least two hours more, the nearer the better. "
                "Only one whose hours that day you confirmed.")
        thu, fri = "Thursday 08 January 2026 from 15:30", "Friday 09 January 2026 from 15:30"
        self.assertEqual(self.input(self.out()), want.format("Sampleville, XY 00000", "a family with children", thu))
        self.assertEqual(self.input(self.out(tomorrow=True, plan=2, area="")), want.replace(", for {}", "", 1).format("Hometown", fri))
        self.assertIn("from 16:10", self.input(self.out(), now=NOW.replace(hour=16, minute=10)))
        for area in ("12 Elm Rd", "Room 5, Sampleville", "Sampleville 1234567", "https://x.example", "Kim: bring boots"):
            self.assertIsNone(self.input(self.out(area=area)), area)                 # a street, a room, a link, a note: never sent
        for home in (b"", b"Home", None, b"12 Elm Rd"):
            self.assertIsNone(self.input(self.out(area=""), home), home)

    def test_the_finished_request_says_only_children_and_a_small_celebration(self):   # 31 Dec: whatever kind of plan it is
        import puffs_plan
        self.assertFalse(puffs_plan.NEW_WORDS)
        rest = re.compile(r"One place in or near ZIP code 00000((?:, for [a-z -]+)*), open on Thursday 08 January 2026 from 15:30 for at least two hours more, "
                          r"the nearer the better\. Only one whose hours that day you confirmed\.")
        got = {}
        for title in ("Zebra day camp", "Zebra date night", "Zebra book club", "Zebra conference", "Zebra knots"):
            m = rest.fullmatch(self.input(self.out(area="00000", plan=self.l.nt_plan(title.encode()))))
            got[title] = m[1]
            self.assertEqual(m[1], puffs_plan.in_request(puffs_plan.kind(title)) + ", for a small celebration")     # the Mac's: the same
        kids, none = ", for a family with children, for a small celebration", ", for a small celebration"
        self.assertEqual(list(got.values()), [kids, none, none, none, kids])         # (no kind to be seen in the title: as with children)
        for plan in range(5):
            self.assertIn(rest.fullmatch(self.input(self.out(area="00000", plan=plan)))[1], (kids, none))

    def test_words_in_front_of_the_town_never_get_out(self):
        import puffs_notice
        for where in ("Back gate by Kim Exampleton, XY 00000", "Kim Example's house Exampleton, XY", "Ring twice Exampleton", "Upstairs with Kim, Exampleton, XY 00000",
                      "Gate code word Zebra\nExampleton, XY 00000", "Kim Example Exampleton",
                      "Hall, Kim Example, XY", "Hall, Kim Exampleton, XY", "Hall, Kim, XY", "Hall, Zebra Birthday, XY", "Zebra party, Kim Exampleton, XY 00000", "Hall, Ring Gala Exampleton, XY"):
            for plan in range(5):
                b = C.create_string_buffer(48)
                self.l.nt_area(b, C.c_size_t(48), where.encode())
                sent = (self.input(self.out(area=b.value.decode(), plan=plan)) or "") + " | " + puffs_notice.area_of(where)
                self.assertNotRegex(sent, "(?i)kim|gate|house|ring|upstairs|zebra|code word|twice", where)

    def test_the_whole_request(self):
        j = json.loads(self.l.rd_request(b"some-model", b"One place", False))
        self.assertEqual(j, {"model": "some-model", "store": False, "reasoning": {"effort": "medium"}, "max_output_tokens": 4000,
                             "instructions": puffs_ahead.FIND, "tools": [{"type": "web_search"}], "input": "One place"})   # the Mac's words; no location
        self.assertEqual(json.loads(self.l.rd_request(b"m", b"x", True))["reasoning"], {"effort": "low"})
        c = read("ready_place.c")
        self.assertEqual(len(re.findall(r"\brd_input\(", c)), 1)
        self.assertRegex(c, r"rd_request\(model, in, ")                              # what rd_input made, nothing beside it
        self.assertNotIn("title", c)

    # ---- what comes back
    def test_a_place_that_fits_and_what_it_cost(self):
        p, usd = self.find(FULL)
        self.assertEqual((p.name, p.addr, p.hours, p.until, p.good, p.reason[0].value, p.reason[1].value),
                         (b"Blue Teapot", b"1 Sample St, Exampleton", b"Open till 8 PM", b"20:00", b"cinnamon buns", b"five minutes away", b"good for children"))
        self.assertAlmostEqual(usd / 1e6, live.gpt_cost({"input_tokens": 9000, "input_tokens_details": {"cached_tokens": 1000}, "output_tokens": 700}, 2), places=5)

    def test_only_with_that_days_hours_and_no_event(self):
        for bad in ({"until": ""}, {"until": "16:45"}, {"hours": ""}, {"until": "8 PM"}, {"until": "29:00"}, {"name": ""}, {"address": ""}, {"name": "Town Hall New Year's Party"},
                    {"name": "Jazz Festival"}, {"until": 5}, {"name": None}):
            self.assertIsNone(self.find({**FULL, **bad})[0], bad)
        self.assertTrue(self.find({**FULL, "until": "01:00"})[0])                      # past midnight is open
        self.assertTrue(self.find({**FULL, "name": "Evelyn's Partyline Cafe"})[0])     # (whole words only)
        self.assertIsNone(self.find(FULL, status="incomplete")[0])
        for text in ("", "nothing", "}{", '{"name": "A', "[1]"):
            self.assertIsNone(self.find(None, text=text)[0], text)
        p, usd = Place(), C.c_int()
        for junk in (b"", b"[]", b"{}", b'{"output":5,"usage":[]}', b'{"output":[{"type":"message","content":3}]}'):
            self.assertFalse(self.l.rd_read(junk, C.byref(self.out()), int(NOW.timestamp()), C.byref(p), C.byref(usd)))

    def test_no_links_and_no_zip_codes_as_the_mac(self):
        for r in (["Kids menu ([site.example](https://site.example/a?b))", "In ZIP code 00000"], ["In 00002", "Area code 555", "Quiet"], ["see https://x.example now", "a  b"], ["zipline", 5, "", "late"]):
            mac = puffs_ahead._place({**FULL, "reasons": r}, "Sampleville, XY 00000")
            p = self.find({**FULL, "reasons": r})[0]
            self.assertEqual([x.value.decode() for x in p.reason if x.value], mac["reasons"], r)
            self.assertEqual(p.near, "near" in mac, r)
        long = {**FULL, "good": "very " * 40, "name": "Blue " * 30}
        p = self.find(long)[0]
        self.assertTrue(p.good.decode().endswith("very") and p.name.decode().endswith("Blue"))

    # ---- once per event, never both
    def next(self, k, o, now=NOW, mac=False, home=True, gone=3600, tried=0):
        return self.l.rd_next(C.byref(k), C.byref(o), int(now.timestamp()), mac, home, gone, tried)

    def test_the_mac_looks_while_it_is_on(self):
        k, o = Kept(), self.out()
        self.assertEqual(self.next(k, o, mac=True, gone=0), ASK_MAC)
        self.assertEqual(self.next(k, o, mac=True, home=False, gone=0), NOTHING)
        self.assertEqual(self.next(k, o, gone=300), NOTHING)                          # just asleep: perhaps only for a moment
        self.assertEqual(self.next(k, o), SEARCH)
        t = int(NOW.timestamp())
        self.assertEqual(self.next(k, o, tried=t - 300), NOTHING)
        self.assertEqual(self.next(k, o, tried=t - 1000), SEARCH)

    def test_once_an_event_twice_at_most_and_a_daily_limit(self):
        k, t = Kept(), int(NOW.timestamp())
        for _ in range(2):
            self.assertEqual(self.next(k, self.out()), SEARCH)
            self.l.rd_count(C.byref(k), t)
        self.assertEqual(self.next(k, self.out()), NOTHING)
        self.assertEqual(self.next(k, self.out(id=8)), NOTHING)                       # another event the same day: the day's two are used
        self.assertEqual((k.id, k.tries, k.day_n), (8, 0, 2))
        tomorrow = self.out(id=8, tomorrow=True)
        self.assertEqual(self.next(k, tomorrow, now=NOW + dt.timedelta(days=1)), SEARCH)
        k.have = True
        self.assertEqual(self.next(k, tomorrow, now=NOW + dt.timedelta(days=1)), NOTHING)
        self.assertEqual(self.next(Kept(), self.out(frm="21:45")), NOTHING)           # too late to go anywhere

    def test_the_macs_own_is_taken_over(self):
        from unittest import mock
        import threading
        r = puffs_ahead.Ready.__new__(puffs_ahead.Ready)
        r.lock, r.done, r.now = threading.Lock(), mock.Mock(is_set=lambda: True), lambda: NOW
        r.event, r.kept = {"id": "e", "day": "2026-01-08", "from": "15:30", "area": "Sampleville, XY 00000", "kind": "kids"}, {"id": "e", "tries": 1, "place": {**FULL, "near": "x"}}
        k, o, t = Kept(), self.out(), int(NOW.timestamp())
        self.next(k, o)
        self.assertTrue(self.l.rd_mac(r.handover()[1], C.byref(o), t, C.byref(k)))
        self.assertEqual((k.have, k.mac, k.p.name, k.p.near), (True, True, b"Blue Teapot", True))
        self.assertEqual(self.next(k, o), NOTHING)                                    # the Mac goes off: nothing more is paid
        other = Kept()
        self.assertFalse(self.l.rd_mac(r.handover()[1], C.byref(self.out(frm="16:00")), t, C.byref(other)))   # another event's
        self.assertFalse(other.have or other.none)
        r.kept = {"id": "e", "tries": 1, "none": True}
        self.assertTrue(self.l.rd_mac(r.handover()[1], C.byref(o), t, C.byref(other)))
        self.assertEqual((other.have, other.none), (False, True))
        self.assertFalse(self.l.rd_mac(b"", C.byref(o), t, C.byref(other)))

    # ---- in the talk
    def kept(self, **p):
        k, o = Kept(), self.out()
        self.next(k, o)
        k.have, k.p = True, self.find({**FULL, **p})[0]
        return k, o

    def test_offered_while_it_makes_sense(self):
        k, o = self.kept()
        good = lambda h, m, out=o: self.l.rd_good(C.byref(k), C.byref(out), int(NOW.replace(hour=h, minute=m).timestamp()))  # noqa: E731
        self.assertTrue(good(19, 20))
        self.assertFalse(good(19, 45))
        self.assertFalse(good(12, 0, self.out(id=9)))
        self.assertFalse(self.l.rd_good(C.byref(k), C.byref(o), int((NOW + dt.timedelta(days=1)).timestamp())))

    def test_told_short_and_its_card_has_the_drive(self):
        k, _ = self.kept(reasons=["In 00000", "good for children"])
        k.drive = 12
        b = C.create_string_buffer(900)
        n = self.l.rd_tell(C.byref(k), False, b, 900)
        s = b.value.decode()
        self.assertEqual(n, len(b.value))
        self.assertIn("ready for after it today", s)
        self.assertIn("Blue Teapot, 1 Sample St, Exampleton; Open till 8 PM; close to where that is; good for children; cinnamon buns; 12 min drive from home.", s)
        self.assertLess(n, 520)                                                       # what a Mac-off talk carries for it
        self.assertEqual(self.l.rd_tell(C.byref(k), True, b, 100), 0)
        self.assertEqual(b.value, b"")
        c = C.create_string_buffer(512)
        self.assertTrue(self.l.rd_card(C.byref(k), c, 512))
        self.assertEqual(json.loads(c.value), {"place": 1, "name": "Blue Teapot", "addr": "1 Sample St, Exampleton", "hours": "Open till 8 PM", "drive": "12 min drive"})
        self.assertEqual(dt.datetime.fromtimestamp(self.l.rd_at(C.byref(self.out(tomorrow=True)), int(NOW.timestamp()))), NOW.replace(day=9, hour=15, minute=30))

    # ---- on Puffs
    def test_only_while_nothing_goes_on(self):
        c = read("ready_place.c")
        q = c[c.index("static bool quiet(void)"):c.index("static void with_map")]
        for has in ("sync_connected()", "(app_screen_dark() || !app_on_battery())", "!talking()", "!mapbox_on()", "!mycal_on()", "!draw_busy()", ">= RAM_FREE", ">= PSRAM_FREE"):
            self.assertIn(has, q)
        self.assertRegex(c, r"#define RAM_FREE +\(40 \* 1024\)")
        self.assertRegex(c, r"#define PSRAM_FREE \(300 \* 1024\)")
        self.assertIn("app_idle_ms() < CHORE_STILL_MS", c)
        s = c[c.index("static int search("):c.index("static void look(void)")]
        self.assertEqual(s.count("!talking()"), 4)                                     # given up as a talk begins
        k = c[c.index("static void look(void)"):]
        self.assertLess(k.index("rd_count(k, now);"), k.index("asked = save();"))      # counted, and on the card, before it is paid for
        self.assertLess(k.index("asked = save();"), k.index("if (asked && (status = search("))

    def test_a_talk_ends_even_its_connecting(self):
        c = read("ready_place.c")
        s = c[c.index("static int search("):c.index("static void look(void)")]
        self.assertRegex(c, r"#define CONNECT_MS 3000\n")
        self.assertIn('live_openai_step("https://api.openai.com/v1/responses", key, 100)', s)          # never one blocking connect
        self.assertRegex(s, r"while \(!talking\(\) && [^\n]*< CONNECT_MS && \(e = esp_http_client_open\(c, n\)\) == ESP_ERR_HTTP_EAGAIN\) vTaskDelay")
        self.assertRegex(read("live.c"), r"live_openai_step\([^)]*\) \{ return month_ok\(MO_SEARCH\) \? openai_client_as\(url, key, timeout_ms, true, false\) : NULL; \}")
        self.assertIn(".is_async = async", read("live.c"))

    def test_the_month_adds_up(self):
        k, t = Kept(), int(NOW.timestamp())
        self.l.rd_paid(C.byref(k), C.c_int64(t), 43000)
        self.l.rd_paid(C.byref(k), C.c_int64(t), 50000)
        self.assertEqual(k.month_usd, 93000)
        self.next(k, self.out(id=5))                                                   # another event: the month stays
        self.assertEqual(k.month_usd, 93000)
        self.l.rd_paid(C.byref(k), C.c_int64(t + 40 * 86400), 1000)
        self.assertEqual(k.month_usd, 1000)

    def test_wired(self):
        self.assertIn("ready_init();", read("main.c"))
        self.assertIn("ready_tick();", read("main.c"))
        self.assertIn('"ready_place.c" "ready_logic.c"', read("CMakeLists.txt"))
        self.assertIn("ready_tell(d, now, more + strlen(more), RD_TELL_MAX)", read("mailcal.c"))
        self.assertIn("live_place_after(card, true);", read("ready_place.c"))
        b = (ROOT / "companion" / "puffs_bridge.py").read_text()
        at = b[b.index('if path == "/place/ready":'):]
        self.assertLess(at.index("self._sealed_home()"), at.index("live_link.place()"))

    def test_nothing_of_it_in_the_logs(self):
        for line in re.findall(r"use_log\((.*?)\);", read("ready_place.c"), re.S):
            self.assertNotRegex(line, r"\bp\.|name|addr|area|city|\bin\b[,)]|\bb[,)]")

    def test_the_harness_reads_its_line(self):
        import on_puffs
        fmt = re.search(r'use_log\("(place ahead: [^"]+)"', read("ready_place.c"))[1].replace("%03d", "%d")
        line = fmt.replace("%u", "%d") % ("looked up here", "ready", 200, 1, 1, 43, 21000, 60, 900, 0, 21)
        self.assertIn("place ahead: 1 ready (0 from the Mac), 1 searches, $0.043, told in 0 talks", on_puffs.report(line.replace("$0.43", "$0.043"))[0])


    def test_gone_after_its_day_but_not_its_count(self):
        k, day = Kept(), lambda d: int(self.l.nt_day(C.c_int64(int(d.timestamp()))))
        self.l.rd_forget.restype = C.c_bool
        k.id, k.day, k.have, k.drive, k.day_of, k.day_n, k.p.name = 7, day(NOW), True, 12, day(NOW), 2, b"Blue Teapot"
        self.assertFalse(self.l.rd_forget(C.byref(k), C.c_int64(int(NOW.replace(hour=23, minute=59).timestamp()))))
        self.assertTrue(k.have)
        after = C.c_int64(int((NOW + dt.timedelta(days=1)).timestamp()))
        self.assertTrue(self.l.rd_forget(C.byref(k), after))
        self.assertEqual((k.id, k.have, k.drive, k.p.name, k.day_of, k.day_n), (0, False, 0, b"", day(NOW), 2))
        self.assertFalse(self.l.rd_forget(C.byref(k), after))               # saved once
        c = read("ready_place.c")
        tick = c[c.index("void ready_tick(void)"):]
        self.assertLess(tick.index("rd_forget("), tick.index("quiet()"))     # on battery with the screen on too
        self.assertIn('mapbox_ahead("", "", 0)', tick)
        self.assertIn('FILE_PATH ".part"', c[c.index("void ready_init(void)"):c.index("static bool save(void)")])


if __name__ == "__main__":
    unittest.main()
