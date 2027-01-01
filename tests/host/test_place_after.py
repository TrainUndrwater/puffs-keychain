"""A place's card in a call Puffs runs itself comes once the place has been said, under the words (the Mac's rule, 31 Dec).
place_after_logic.c played through second by second, and its way to know a name checked against the Mac's. Everything made up."""
import ctypes as C
import pathlib
import random
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path[:0] = [str(ROOT / "companion")]
import puffs_ahead  # noqa: E402

read = lambda n: (FW / n).read_text()  # noqa: E731
WAIT, LINE, SHOW = 0, 1, 2
NAME = b"The Blue Teapot Sampleton"


class After(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "a.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-g", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=undefined",
                        "-o", str(so), str(FW / "place_after_logic.c")], check=True)
        cls.l = C.CDLL(str(so))
        cls.l.pa_named.restype = cls.l.pa_hold.restype = C.c_bool
        cls.l.pa_words.argtypes = [C.c_void_p, C.c_bool, C.c_char_p, C.c_int64]
        cls.l.pa_hold.argtypes = [C.c_void_p, C.c_char_p, C.c_bool, C.c_int64]
        cls.l.pa_tick.argtypes = [C.c_void_p, C.c_bool, C.c_int64]

    def play(self, *what, until=12000, name=NAME, looking=lambda ms: False, p=None, must=False):
        """what: (ms, who, words). Its card asked for at 0; what the screen gets: [(ms, LINE or SHOW)]"""
        if p is None:
            p = C.create_string_buffer(2048)
            self.l.pa_begin(p)
        self.assertTrue(self.l.pa_hold(p, name, must, 0))
        got, what = [], sorted(what)
        for ms in range(0, until, 100):
            while what and what[0][0] <= ms:
                t, who, w = what.pop(0)
                self.l.pa_words(p, who == "you", w.encode(), t)
            a = self.l.pa_tick(p, looking(ms), ms)
            if a:
                got.append((ms, a))
        return got

    def test_after_the_words_under_the_line(self):
        said = [(1000 + 200 * i, "puffs", w + " ") for i, w in enumerate("Aw, last day! How about the Blue Teapot after? It's close by.".split())]
        got = self.play(*said)
        self.assertEqual([a for _, a in got], [LINE, SHOW])
        self.assertGreaterEqual(got[0][0], said[-1][0] + 1200)       # the answer's all there
        self.assertLess(got[0][0], said[-1][0] + 1400)
        self.assertIn(got[1][0] - got[0][0], (300, 400))

    def test_never_put_off_by_them_talking(self):
        got = self.play((500, "puffs", "How about the Blue Teapot? "), (900, "you", "Oh, nice"), (1100, "you", " idea"))
        self.assertEqual(got, [(900, SHOW)])                         # under their words: the card alone
        got = self.play((500, "puffs", "How about the Blue Teapot? "), (1800, "you", "Oh"), (1900, "you", " nice"), (2000, "you", " one"))
        self.assertEqual([a for _, a in got], [LINE, SHOW])          # its line was out: nothing stops the card

    def test_a_long_breath_before_its_name(self):
        got = self.play((500, "puffs", "What a week. "), (2600, "puffs", "How about the Blue Teapot? "))
        self.assertGreaterEqual(got[0][0], 3800)
        got = self.play((500, "puffs", "Here you go. "))              # never named: later
        self.assertEqual(got[0], (3000, LINE))

    def test_waits_for_the_answer(self):
        self.assertEqual(self.play((0, "you", "Where to?")), [])      # nothing said yet: no card on its own
        got = self.play((200, "puffs", "Ooh. "), (6000, "puffs", "Try the Blue Teapot. "), looking=lambda ms: ms < 5500)
        self.assertGreaterEqual(got[0][0], 7200)                      # "Ooh" is only the wait

    def test_once_a_place(self):
        p = C.create_string_buffer(2048)
        self.l.pa_begin(p)
        self.assertEqual(len(self.play((500, "puffs", "The Blue Teapot. "), p=p)), 2)
        self.assertFalse(self.l.pa_hold(p, NAME, False, 20000))
        self.assertTrue(self.l.pa_hold(p, b"Another Place", False, 20000))
        self.l.pa_begin(p)                                            # another call
        self.assertTrue(self.l.pa_hold(p, NAME, False, 0))

    def test_a_place_told_of_shows_only_once_it_is_named(self):
        self.assertEqual(self.play((500, "puffs", "You're free till four. "), (3000, "you", "Thanks"), must=True), [])
        got = self.play((500, "puffs", "You're free till four. "), (5000, "you", "And after?"), (6000, "puffs", "The Blue Teapot. "), must=True)
        self.assertEqual([a for _, a in got], [LINE, SHOW])
        self.assertGreaterEqual(got[0][0], 7200)
        p = C.create_string_buffer(2048)
        self.l.pa_begin(p)
        self.assertTrue(self.l.pa_hold(p, NAME, True, 0))
        self.assertFalse(self.l.pa_hold(p, b"Blue Teapot", False, 100))     # asked to show it as well: the one that waits has its drive
        self.assertTrue(self.l.pa_hold(p, b"Another Place", False, 200))    # they wanted something else

    def test_a_long_answer(self):
        got = self.play(*[(100 * i, "puffs", "words and more words ") for i in range(80)], (8000, "puffs", "The Blue Teapot. "), (8100, "puffs", "x" * 900), (8200, "puffs", " Blue Teapot."))
        self.assertGreaterEqual(got[0][0], 9400)

    def test_named_as_the_mac_does(self):
        names = ["The Blue Teapot Sampleton", "Blue Teapot", "Caf\u00e9 Example", "Joe's Pizza", "The Coffee House", "Ice Cream Shop of Sampleton", "Zed", "Old Mill Bakery & Cafe", "Pizza Kitchen"]
        said = ["How about the Blue Teapot in Sampleton?", "The blue teapots are nice.", "Try Cafe Example", "try Joe\u2019s Pizza!", "a coffee house nearby", "the ice cream shop", "Ice cream shop of",
                "Zed", "Zedd is", "Old Mill is close", "old mill bakery", "pizza kitchen", "", "blue. teapot"]
        r = random.Random(3)
        words = "the blue teapot cafe example joes pizza old mill bakery ice cream shop of sampleton zed".split()
        said += [" ".join(r.choice(words) for _ in range(r.randint(1, 9))) for _ in range(1500)]
        n = 0
        for a in names:
            for s in said:
                want = puffs_ahead._says(s, {"name": a})
                n += want
                self.assertEqual(self.l.pa_named(s.encode(), a.encode()), want, (a, s))
        self.assertGreater(n, 100)

    def test_in_the_build(self):
        live = read("live.c")
        self.assertIn('"place_after_logic.c"', read("CMakeLists.txt"))
        self.assertIn("live_place_after(card, false);", read("live_tools.c"))
        self.assertIn("pa_words(&s_after, you, t, now_ms());", live)
        self.assertIn("place_after_tick(looking || owed);", live)
        self.assertEqual(live.count("    place_after_begin();"), 3)   # as a call begins, as it ends, and as a new link is made inside it
        self.assertIn(puffs_ahead.AfterWords.LINE, read("place_after_logic.h"))
        self.assertIn('live place: its card after the words, %s", now.lined ? "under its line" : "they spoke first"', live)   # tools/harness/on_puffs.py reads it
        for line in re.findall(r"use_log\([^;]*;", live.split("static void place_after_tick(bool looking)   ")[1].split("static void place_after_begin(void)")[0]):
            self.assertNotIn("name", line)


if __name__ == "__main__":
    unittest.main()
