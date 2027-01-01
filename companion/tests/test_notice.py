"""What the calendar shows by itself: a last day, a first day, a clash. Made-up events; today is Thursday 8 January 2026."""
import datetime as dt
import sys
import time
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_notice as n  # noqa: E402
import puffs_tools  # noqa: E402

NOW = dt.datetime(2026, 1, 8, 9, 0)
D = lambda d: dt.date(2026, 1, d)  # noqa: E731


def row(day, title, a="13:30", b="16:30", whole="0", to=None):
    return f"2026-01-{day:02d}T{a}:00-08:00\t2026-01-{to or day:02d}T{b}:00-08:00\t{whole}\tHome\t{title}"


def past(title, *days, area=""):
    return {n.key(title): {"days": {dt.date(2025, 12, -d) if d < 0 else D(d) for d in days}, "area": area}}


class HolidayGap(unittest.TestCase):
    def test_two_days_since_the_holiday_are_enough_for_the_last(self):
        got = n.facts([row(8, "Pottery")], past("Pottery", -30, -31, 6, 7, 8), NOW)      # off 1, 2 and 5 January
        self.assertIn("today is the last one. It was also on Tuesday and Wednesday,", got)

    def test_one_day_since_the_holiday_says_nothing(self):
        self.assertEqual(n.facts([row(8, "Pottery")], past("Pottery", 5, 7, 8), NOW), "")   # missed, never wrong

    def test_the_day_before_a_holiday_is_not_the_last(self):
        self.assertEqual(n.facts([row(8, "Pottery"), row(12, "Pottery")], past("Pottery", 5, 6, 7, 8), NOW), "")

    def test_the_day_after_a_holiday_is_not_the_first(self):
        self.assertEqual(n.facts([row(8, "Pottery"), row(9, "Pottery"), row(12, "Pottery")], past("Pottery", 5, 6, 8), NOW), "")


class Facts(unittest.TestCase):
    def test_the_last_day_of_a_run(self):
        got = n.facts([row(8, "Knot Tying"), row(8, "knot  tying")], past("Knot tying", 5, 6, 7, 8, area="Exampleton, XY 00000"), NOW)
        self.assertEqual(got, n.HEAD + '\n"Knot Tying": today is the last one. It was also on Monday, Tuesday and Wednesday, and the '
                                       'calendar has none in the next 14 days.')

    def test_not_last_when_it_goes_on(self):
        self.assertEqual(n.facts([row(8, "Knots"), row(9, "Knots")], past("Knots", 6, 7, 8, 9), NOW).count("today is the last"), 0)
        self.assertNotIn("last", n.facts([row(8, "Knots"), row(20, "Knots")], past("Knots", 6, 7, 8), NOW))

    def test_a_one_off_a_weekly_and_one_day_before_say_nothing(self):
        self.assertEqual(n.facts([row(8, "Dentist")], past("Dentist", 8), NOW), "")
        self.assertEqual(n.facts([row(8, "Choir")], past("Choir", 1, 8), NOW), "")
        self.assertEqual(n.facts([row(8, "Visit")], past("Visit", 7, 8), NOW), "")

    def test_nothing_without_the_days_ahead_or_before(self):
        self.assertEqual(n.facts(None, past("Knots", 5, 6, 7, 8), NOW), "")
        self.assertEqual(n.facts([row(8, "Knots")], None, NOW), "")
        self.assertEqual(n.facts([row(8, "Knots"), row(9, "Knots"), row(12, "Knots")], {}, NOW), "")   # not in Fastmail: not "first"

    def test_the_first_day(self):
        got = n.facts([row(8, "Knots"), row(9, "Knots"), row(12, "Knots")], past("Knots", 8, 9), NOW)
        self.assertIn('"Knots": today is the first one', got)
        self.assertNotIn("last", got)

    def test_one_entry_over_several_days(self):
        self.assertIn('"Trip": today is the last of its 4 days.', n.facts([row(5, "Trip", "00:00", "23:59", "1", 8)], None, NOW))
        self.assertIn('"Trip": today is the first of its 3 days.', n.facts([row(8, "Trip", "00:00", "23:59", "1", 10)], None, NOW))
        self.assertEqual(n.facts([row(7, "Trip", "00:00", "23:59", "1", 10)], None, NOW), "")
        self.assertEqual(n.facts([row(8, "Party", "20:00", "01:00", "0", 9)], None, NOW), "")

    def test_two_at_once(self):
        got = n.facts([row(8, "Choir", "10:00", "11:00"), row(8, "Dentist", "10:30", "11:30"), row(8, "Lunch", "11:30", "12:00")], None, NOW)
        self.assertEqual(got, n.HEAD + '\n"Choir" and "Dentist" overlap today.')

    def test_only_the_town(self):
        self.assertEqual(n.area_of("12 Elm Rd N\\, Exampleton\\, XY 00000"), "00000")
        for w in ("12 Elm Rd Exampleton, XY", "Hall, Nana Exampleton, XY", "Hall, Nana Gala, XY"):          # more in tests/host/test_notice_puffs.py, the same rule
            self.assertEqual((n.area_of(w), n.area_of(w + " 00000")), ("", "00000"))
        self.assertEqual(n.area_of("Upstairs"), "")
        p = {**past("Knots", 8, area="Exampleton, XY 00000"), **past("Choir", 8, area="Sampleville, XY 00001")}
        self.assertEqual(n.town(p, ["Thu ...  Knots (Home)", "Thu ...  Choir (Home)"], ['"Knots": today is the last one.']), "Exampleton, XY 00000")
        self.assertEqual(n.town(p, ["Thu ...  Knots (Home)", "Thu ...  Choir (Home)"], []), "")


class Server:
    """Fastmail's answer, a series with UNTIL today already written out by it."""
    fail = False

    def me(self):
        return "/home/", set()

    def calendars(self, home):
        return ["/a/"]

    def _req(self, method, url, body, headers):
        assert b"expand" in body
        ev = "".join(f"BEGIN:VEVENT\r\nSUMMARY:Knots\\, tied\r\nDTSTART;TZID=America/Los_Angeles:202601{d:02d}T133000\r\n"
                     "LOCATION:12 Elm Rd\\, Exampleton\\, XY 00000\r\nEND:VEVENT\r\n" for d in (5, 6, 7, 8))
        ev += "BEGIN:VEVENT\r\nSUMMARY:Gone\r\nDTSTART;VALUE=DATE:20260107\r\nSTATUS:CANCELLED\r\nEND:VEVENT\r\n"
        return (500 if self.fail else 207), {}, (
            '<d:multistatus xmlns:d="DAV:" xmlns:c="urn:ietf:params:xml:ns:caldav"><d:response><c:calendar-data>'
            f"BEGIN:VCALENDAR\r\n{ev}END:VCALENDAR</c:calendar-data></d:response></d:multistatus>").encode()


class PastDays(unittest.TestCase):
    def test_a_series_ending_today_read_once_a_day(self):
        asked = []
        p = n.Past(lambda: asked.append(1) or Server(), log=lambda *a: None, now=lambda: NOW)
        p.fetch()
        got = p.get(5)
        p.fetch()
        self.assertEqual(asked, [1])
        self.assertEqual(list(got), ["knots, tied"])
        self.assertIn("today is the last one", n.facts([row(8, "Knots, tied")], got, NOW))

    def test_a_calendar_that_fails_says_nothing_and_is_asked_again(self):
        s, asked = Server(), []
        s.fail = True
        p = n.Past(lambda: asked.append(1) or s, log=lambda *a: None, now=lambda: NOW)
        p.fetch()
        self.assertIsNone(p.get(5))
        s.fail = False
        p.fetch()
        self.assertTrue(p.get(5))

    def test_the_log_says_how_the_read_went_without_titles(self):
        broken = Server()
        broken.fail = True
        for server, word in ((Server(), "the days before read, 14 days, "), (None, "no Fastmail sign-in"), (broken, "couldn't be read")):
            said = []
            p = n.Past(lambda s=server: s, log=said.append, now=lambda: NOW)
            p.fetch()
            p.get(5)
            self.assertEqual(len(said), 1)
            self.assertIn(word, said[0])
            self.assertNotIn("nots", said[0])

    def test_the_log_counts_todays_facts_without_titles(self):
        said, done = [], __import__("threading").Event()
        p = n.Past(Server, log=lambda x: (said.append(x), len(said) == 2 and done.set()), now=lambda: NOW,
                   ahead=lambda: [row(8, "Knots, tied")])
        p.fetch()
        self.assertTrue(done.wait(5))
        self.assertEqual(said[1], "calendar: worth noticing today: 1, a last day: 1")

    def test_the_tool_says_it_and_never_waits_long(self):
        t = object.__new__(puffs_tools.Tools)
        t.cfg = {}
        t.past = n.Past(lambda: None, log=lambda *a: None)
        day = dt.date.today()
        with mock.patch.object(puffs_tools, "calendar_events", lambda d: ["a line"]), \
                mock.patch.object(puffs_tools.Tools, "_days_ahead", staticmethod(lambda: [
                    f"{day}T10:00:00\t{day}T11:00:00\t0\tHome\tChoir", f"{day}T10:30:00\t{day}T11:00:00\t0\tHome\tDentist"])):
            t0 = time.monotonic()
            self.assertEqual(t.t_calendar(1), "a line" + n.HEAD + '\n"Choir" and "Dentist" overlap today.')   # the past never came
            self.assertLess(time.monotonic() - t0, 1.5)
            t.past = None
            self.assertEqual(t.t_calendar(1), "a line")


if __name__ == "__main__":
    unittest.main()
