"""What kind of plan it is (31 Dec): one table, companion/plan_kinds.inc, and the same
answer from the Mac (puffs_plan.py) and Puffs (notice_logic.c). Everything made up."""
import ctypes as C
import pathlib
import random
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "tests" / "host"), str(ROOT / "companion")]
import puffs_ahead  # noqa: E402
import puffs_plan as mac  # noqa: E402

KINDS = ["unclear", "kids", "couple", "friends", "work", "never"]     # notice_logic.h nt_plan_t


class Plan(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "p.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-g", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=undefined",
                        "-DPLAN_NEW_WORDS=1", "-o", str(so), str(ROOT / "firmware/main/notice_logic.c")], check=True)
        cls.l = C.CDLL(str(so))
        now = so.with_name("now.so")                                  # as it is built today
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(now), str(ROOT / "firmware/main/notice_logic.c")], check=True)
        cls.now = C.CDLL(str(now))
        cls.now.nt_plan_who.restype = C.c_char_p
        cls.l.nt_plan_who.restype, cls.l.nt_plan_fits.restype = C.c_char_p, C.c_bool

    def setUp(self):
        self.was, mac.NEW_WORDS = mac.NEW_WORDS, True                 # all five; what goes out today: the last test
        self.addCleanup(setattr, mac, "NEW_WORDS", self.was)

    def test_today_only_children_are_said(self):
        self.assertFalse(self.was)
        mac.NEW_WORDS = False
        for t, want in {"Day camp": "a family with children", "Knots": "a family with children", "Date night": "", "Book club": "", "Team lunch": ""}.items():
            k = mac.kind(t)
            self.assertEqual((mac.who(k), self.now.nt_plan_who(self.now.nt_plan(t.encode())).decode()), (want, want), t)
        self.assertEqual((mac.kind("Work"), KINDS[self.now.nt_plan(b"Work")]), ("never", "never"))
        self.assertEqual({mac.who(k) for k in KINDS[:5]} | {self.now.nt_plan_who(i).decode() for i in range(6)}, {"a family with children", ""})

    def both(self, title):
        kept = " ".join(title.split()).encode()[:mac.TITLE]           # what Puffs keeps of it
        k = mac.kind(title)
        self.assertEqual(KINDS[self.l.nt_plan(kept)], k, title)
        return k

    def test_by_its_words(self):
        for want, titles in {
                "kids": ["Day camp", "Kids' yoga", "Kid\u2019s pottery", "SCHOOL play", "Swim lessons", "Play-date at the park", "Preschooler party", "Cub Scouts", "Kids book club"],
                "couple": ["Date night", "Date night, kids at Grandma's", "Our anniversary", "Couples massage"],
                "friends": ["Book club", "Girls' night", "High school reunion", "Dinner with friends", "Baby shower", "Poker"],
                "work": ["Design conference", "Team lunch", "Work trip", "Offsite", "Internship"],
                "never": ["Work", "Sales meetings", "Stand-up", "On-call", "Dr. Example", "Chemotherapy", "Parent-teacher conference", "School project", "Child support", "Kids dentist"],
                "unclear": ["Yoga", "Pottery", "Knot tying", "Workshop", "Boot camp", "Family reunion", "Camping", "A couple of errands", "Lunch with Kim", "", "\u6f22\u5b57", "''"]}.items():
            for t in titles:
                self.assertEqual(self.both(t), want, t)

    def test_every_row_and_ten_thousand_titles(self):
        self.assertGreater(len(mac.ROWS), 100)
        n = (ROOT / "companion/plan_kinds.inc").read_text()
        self.assertEqual(len(re.findall(r"^PLAN", n, re.M)), len(mac.ROWS) + len(mac.WHO) + len(mac.KIDS_ONLY))   # no line the Mac can't read
        for k, w in mac.ROWS:
            self.assertRegex(w, r"^[a-z]+( [a-z]+|\*)?$")
            self.assertIn(k, KINDS)
            self.both(w.rstrip("*"))
        r = random.Random(5)
        words = [p for _, w in mac.ROWS for p in w.rstrip("*").split()] + ["Kim's", "of", "caf\u00e9", "\u2019", "2", "x" * 30, "the", "\u212aids", "last"]
        seen = set()
        for _ in range(10000):
            t = r.choice(["", " "]) + "".join(r.choice([str.lower, str.title, str.upper])(r.choice(words)) + r.choice(["", "", "s", "'s"]) + r.choice([" ", " ", "  ", "-", ", ", "/", ""]) for _ in range(r.randint(1, 6)))
            seen.add(self.both(t))
        self.assertEqual(seen, set(KINDS))

    def test_all_that_is_ever_said_of_it(self):
        want = {"kids": "a family with children", "couple": "two grown-ups", "friends": "a small group of friends", "work": "a few people from work", "unclear": "a few people"}
        self.assertEqual(mac.WHO, want)
        self.assertEqual({k: self.l.nt_plan_who(i).decode() for i, k in enumerate(KINDS[:5])}, want)

    def test_a_reason_for_children_only_with_children(self):
        for reason, only in (("Kids menu", True), ("good for children", True), ("Kid-friendly", True), ("Family-friendly", True), ("high chairs", True), ("kidney pie", False),
                             ("family owned", False), ("drinks for grown-ups", False), ("five minutes away", False), ("", False)):
            for i, k in enumerate(KINDS[:5]):
                want = k == "kids" or not only
                self.assertEqual((self.l.nt_plan_fits(reason.encode(), i), mac.fits(reason, k)), (want, want), (reason, k))

    def test_in_a_talk_from_the_outings_own_line(self):
        k = puffs_ahead._kind_of
        a, b, c = ("Thu 2026-01-08 13:00-15:30  Day camp (Home)", "Thu 2026-01-08 18:00-20:00  Date night (Home)", "Thu 2026-01-08 09:00-10:00  Work (Job)")
        self.assertEqual((k([a, b, c], "15:30"), k([a, b, c], "20:00"), k([a, b], "17:00"), k([a], None), k([c], "10:00"), k([], "x")), ("kids", "couple", "unclear", "kids", "unclear", "unclear"))


if __name__ == "__main__":
    unittest.main()
