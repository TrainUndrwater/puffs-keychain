"""29 Dec 1:42 PM: long words in the bar at the top of home ran off the round glass. Every text it can show fits,
with the widest battery state, and a name of any length is cut (ui_status_logic.c)."""
import ctypes
import math
import pathlib
import re
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731
FONT = read("inter_semibold_16.c")
ADV = [int(x) for x in re.findall(r"\.adv_w = (\d+)", FONT)]
MAPS = [tuple(map(int, m)) for m in re.findall(r"\.range_start = (\d+), \.range_length = (\d+), \.glyph_id_start = (\d+)", FONT)]
OFS = [int(x) for x in re.search(r"glyph_id_ofs_list_3\[\] = \{([^}]*)\}", FONT)[1].replace("\n", " ").split(",") if x.strip()]
WIDTH = {a + i: ADV[g + (OFS[i] if a == 8211 else i)] for a, n, g in MAPS for i in range(n) if a != 8211 or i == 0 or OFS[i]}
GLASS, TOP = 466, 16


def text_w(t):   # without kerning, which only closes letters up; a letter the font lacks counts as a wide one
    return math.ceil(sum(WIDTH.get(ord(c), 320) for c in t) / 16)


class Parts(ctypes.Structure):
    _fields_ = [("head", ctypes.c_int), ("bolt", ctypes.c_int), ("dots", ctypes.c_bool), ("bell", ctypes.c_bool), ("batt", ctypes.c_bool)]


class Fit(ctypes.Structure):
    _fields_ = [("text", ctypes.c_char * 64), ("w", ctypes.c_int), ("pad", ctypes.c_int), ("gap", ctypes.c_int), ("div", ctypes.c_int),
                ("dots", ctypes.c_bool), ("bell", ctypes.c_bool)]


MEASURE = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_char_p)


class StatusFit(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "f.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-Wall", "-Werror", "-o", so, FW / "ui_status_logic.c", FW / "music_ask_logic.c"], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.ma_short.restype = ctypes.c_char_p
        cls.max = cls.lib.ui_status_max_w(GLASS, TOP)
        cls.halves = []
        cls.measure = MEASURE(lambda b: text_w(b.decode(errors="replace")) + (cls.halves.append(b) or 0 if "\ufffd" in b.decode(errors="replace") else 0))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def fit(self, text, head=20, bolt=9, dots=False, bell=True):
        f = Fit()
        self.lib.ui_status_fit(text.encode(), Parts(head, bolt, dots, bell, True), self.max, self.measure, ctypes.byref(f))
        x, y = f.w / 2, GLASS / 2 - TOP
        self.assertLessEqual(math.hypot(x, y), GLASS / 2, text)   # its upper corners lie inside the glass (its lower ones too, then)
        said = f.text.decode()
        parts = 2 * f.pad + head + text_w(said) + 31 + ((head > 0) + bool(said)) * f.gap + (4 + bolt if bolt else 0)
        self.assertGreaterEqual(f.w, parts, text)                 # the battery and the badge always have their place
        self.assertGreaterEqual(f.pad, 12)
        self.assertEqual(self.halves, [])                         # no letter cut in half
        return f, said

    def test_every_fixed_text_fits_whole(self):
        whys = re.findall(r'return "((?:The TV|Speakers|Sonos)[^"]*)"', read("music.c")) + re.findall(r'\{ FIND_\w+, "[^"]*", "([^"]*)" \}', read("music.c"))
        self.assertGreaterEqual(len(whys), 7)
        for w in whys:
            self.assertNotEqual(self.lib.ma_short(w.encode()), self.lib.ma_short(b"?"), w)   # each has a short form of its own
        says = [self.lib.ma_short(w.encode()).decode() for w in whys + ["anything else"]]
        says += [s.encode().decode("unicode_escape").encode("latin-1").decode() for s in re.findall(r'pill_say\([^;]*?"([^"]+)", pill_tapped', read("music.c"))]
        says += ["Playing", "Volume is 0\nMuted"]
        self.assertGreaterEqual(len(says), 12)
        for s in says:
            for bolt in (0, 9):
                for bell in (False, True):
                    _, said = self.fit(s, bolt=bolt, bell=bell)
                    self.assertIn(said, s.split("\n"))            # whole, never cut
        for n in ("1 alert", "9 alerts", "99 alerts"):
            self.assertEqual(self.fit(n, head=10)[1], n)
        for d in ("Drawing", "Updating\nUpdate"):
            self.assertIn(self.fit(d, dots=True)[1], d.split("\n"))

    def test_roomy_when_it_can_be(self):
        f, said = self.fit("1 alert", head=10, bolt=0, bell=False)
        self.assertEqual((f.pad, f.gap, f.div, said), (14, 8, 2, "1 alert"))   # as it was
        f, said = self.fit("", head=0, bell=False)
        self.assertEqual((f.div, said), (-1, ""))

    def test_a_name_of_any_length(self):
        for name in ("Playing in the " + "Long " * 12, "Playing " + "x" * 60, "x" * 60, "Playing " * 40, "\u00c9l\u00e8ne " * 9, "\u00e9" * 50,
                     "\U0001f3b5" * 14, "Playing \U0001f3b5\U0001f3b5\U0001f3b5\U0001f3b5\U0001f3b5"):
            _, said = self.fit(name)
            self.assertTrue(said.endswith("\u2026"), said)
            self.assertNotIn(" \u2026", said)
        self.assertEqual(self.fit("Playing in the Very Large Upstairs Sunroom", bolt=0, bell=False)[1], "Playing\u2026")

    def test_it_is_built_in(self):
        u, m = read("ui_status.c"), read("music.c")
        self.assertIn("ui_status_max_w(466, PILL_Y), text_w, &f);", u)
        self.assertEqual(u.count("lv_label_set_text(l, "), 1)      # one place sets the words, the ones that fit
        self.assertIn("lv_label_set_text(l, f.text);", u)
        self.assertIn("if (f.div >= 0 && (f.bell || b.known)) {", u)      # no line with nothing after it (home, 29 Dec 8:16 PM)
        self.assertNotIn("Starting music in", m)
        self.assertIn('strncmp(what, "barsay ", 7)', read("nav.c"))


if __name__ == "__main__":
    unittest.main()
