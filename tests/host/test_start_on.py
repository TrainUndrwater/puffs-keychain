"""31 Dec: some speakers play only when music starts on them first and the others are added after. The room that music starts on by
itself (a private setting): it leads alone, and the others join once its position moves, on every way to start music. Made-up speakers: one
that stays silent as a member, and as a leader that had others with it from the start. Here it is the Loft. Nothing plays, no network."""
import pathlib
import random
import statistics
import sys
import tempfile
import unittest

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import start_world as W  # noqa: E402

UP = ("Attic", "Bunk Room", "Pantry")
WITH_LOFT = {r: "Loft" for r in UP}
WITH_ATTIC = {r: "Attic" for r in ("Loft", "Bunk Room", "Pantry")}
LINK = "x-rincon-cpcontainer:made-up-1"
JOIN, OUT = "SetAVTransportURI", "BecomeCoordinatorOfStandaloneGroup"


def tap(room):
    return lambda c: (c.look(), c.sd_select(room.encode()), c.tap(b"r1"))[-1]


def press(room):
    return lambda c: (c.look(), c.sd_select(room.encode()), c.press_play())[-1]


# name -> (how they are grouped, who plays, how it is asked for, what a quiet leader has loaded)
WAYS = {
    "by voice, all apart": (None, None, None, None),
    "by voice, one group": (WITH_LOFT, None, None, None),
    "by voice, while it plays": (WITH_LOFT, "Loft", None, None),
    "by voice, another one plays": (WITH_ATTIC, "Attic", None, None),
    "by voice, known, one group": (WITH_LOFT, None, None, None),
    "a Recent, one group": (WITH_LOFT, None, tap("Loft"), None),
    "a Recent, another one leads": (WITH_ATTIC, None, tap("Attic"), None),
    "Play, one group": (WITH_LOFT, None, press("Loft"), "Loft"),
    "Play, another one leads": (WITH_ATTIC, None, press("Attic"), "Attic"),
}


def go(so, way, first="Loft", seed=1, change=None, rest=60000):
    lead, plays, how, loaded = WAYS[way]
    w = W.World(random.Random(seed), lead=lead, playing=[plays] if plays else [])
    w.first, w.how, w.alone, w.vol = first, how, "Loft", {r: 20 + i for i, r in enumerate(W.ROOMS)}
    w.recent = [("Quiet piano", LINK)] if how or "known" in way else []
    if loaded:
        w.q[loaded].update(state="PAUSED_PLAYBACK", new=True)
    if change:
        change(w)
    w.run(so, rest=rest)
    return w


class StartOn(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = tempfile.TemporaryDirectory()
        cls.so = W.build(HERE.parents[1] / "firmware" / "main", pathlib.Path(cls.dir.name))

    @classmethod
    def tearDownClass(cls):
        cls.dir.cleanup()

    def together(self, w):
        self.assertEqual(len({w.lead[r] for r in (*UP, "Loft")}), 1, w.lead)
        self.assertNotIn(w.lead["Den"], (w.lead["Loft"],))
        self.assertEqual(w.vol, {r: 20 + i for i, r in enumerate(W.ROOMS)})      # each at its own

    def test_heard_on_every_way(self):
        for way in WAYS:
            for seed in range(6):
                with self.subTest((way, seed)):
                    w = go(self.so, way, seed=seed)
                    self.assertIsNotNone(w.heard, w.log)
                    self.together(w)
                    self.assertLess(w.all_at - w.plays_at, 3500)
                    joins = [t for t, r, a in w.calls if a == JOIN and r in UP]
                    self.assertGreater(min(joins), w.plays_at)                # nobody before it plays

    def test_without_the_setting_all_as_it_was(self):
        heard = [go(self.so, way, first="").heard for way in WAYS]
        self.assertEqual(heard, [None] * len(WAYS))

    def test_a_room_that_is_gone_or_renamed_is_no_setting(self):
        for way in WAYS:
            a, b = (go(self.so, way, first=f) for f in ("", "Sunroom"))
            told = [[(r, x) for _, r, x in w.calls if not x.startswith("Get")] for w in (a, b)]    # (a Recent asks once more who is grouped)
            self.assertEqual((told[1], b.lead, b.orders, b.heard), (told[0], a.lead, a.orders, a.heard), way)

    def test_it_never_starts(self):
        def silent(w):
            w.loads = [10 ** 6]
        for way in ("by voice, all apart", "by voice, one group", "by voice, another one plays"):
            w = go(self.so, way, change=silent, rest=100000)
            self.assertEqual(len({w.lead[r] for r in UP}), 1)
            self.assertIn(w.lead["Attic"], UP)
            self.assertEqual((w.q[w.lead["Attic"]]["state"], w.orders), ("PLAYING", 2), way)
            sent = [t for t, r, a in w.calls if a == "SENT"]
            self.assertLess(sent[1] - sent[0], 42000)                         # 30 s, and the search again

    def test_it_starts_late(self):                    # it is told to join: never two that play side by side for long
        w = go(self.so, "by voice, all apart", change=lambda w: setattr(w, "loads", [45000]), rest=100000)
        self.together(w)
        self.assertEqual((w.lead["Loft"], w.orders), ("Attic", 2))

    def test_it_is_off(self):
        w = go(self.so, "by voice, all apart", change=lambda w: setattr(w, "off", {"Loft"}))
        self.assertEqual((w.orders, len({w.lead[r] for r in UP}), w.q[w.lead["Attic"]]["state"]), (1, 1, "PLAYING"))

    def test_a_recent_it_refuses_or_leaves(self):
        for adds in (["no"], ["mute"]):
            w = go(self.so, "a Recent, one group", change=lambda w: setattr(w, "adds", list(adds)))
            self.together(w)
            self.assertIn(w.lead["Loft"], UP, adds)
            self.assertEqual(w.q[w.lead["Loft"]]["state"], "PLAYING", adds)

    def test_refused_by_all_they_are_together_again(self):
        w = go(self.so, "a Recent, one group", change=lambda w: setattr(w, "adds", ["no"] * 6))
        self.together(w)
        self.assertIsNone(w.plays_at)


    def test_every_way_with_every_fault(self):
        faults = {
            "loads 20 s": lambda w: setattr(w, "loads", [20000]),
            "loads for ever": lambda w: setattr(w, "loads", [10 ** 6]),
            "off": lambda w: setattr(w, "off", {"Loft"}),
            "another one is off": lambda w: setattr(w, "off", {"Bunk Room"}),
            "without Wi-Fi": lambda w: w.down.append((3000, 15000)),
            "says no to joins": lambda w: setattr(w, "join_no", {"Attic": 2, "Pantry": 1}),
            "joins slowly": lambda w: setattr(w, "join_ms", {r: 2500 for r in W.ROOMS}),
            "one goes on with its own": lambda w: setattr(w, "own", {"Attic", "Pantry"}),
            "one never leaves": lambda w: setattr(w, "stuck", {"Pantry"}),
        }
        for way in WAYS:
            for name, change in faults.items():
                with self.subTest((way, name)):
                    w = go(self.so, way, change=change, rest=110000)
                    heads = {r for r in W.ROOMS if w.lead[r] == r and w.q[r]["state"] == "PLAYING" and r not in w.off and r != "Den"
                             and not (r == "Loft" and name == "loads for ever")}      # (what it played before: it answers nobody any more)
                    self.assertLessEqual(len(heads), 1, (heads, w.lead, w.log))              # never two musics
                    self.assertNotEqual(w.lead["Den"], w.lead["Attic"])
                    self.assertLessEqual(w.orders, 2)
                    if heads:
                        self.assertEqual({w.lead[r] for r in (*UP, "Loft") if r not in w.off and not (r == "Loft" and w.frozen)}, heads, w.log)
                    else:
                        self.assertIn(name, ("loads for ever", "off", "without Wi-Fi"), w.log)


def table(so):
    for way in WAYS:
        row = []
        for first in ("", "Loft"):
            ws = [go(so, way, first=first, seed=s) for s in range(40)]
            med = lambda k: statistics.median(getattr(w, k) or 10 ** 6 for w in ws) / 1000  # noqa: E731,B023
            row.append((sum(w.heard is not None for w in ws), med("plays_at"), med("all_at")))
        (h0, p0, a0), (h1, p1, a1) = row
        print(f"{way:30} heard {h0:2}/40 -> {h1:2}/40   first sound {p0:.1f} -> {p1:.1f} s ({p1 - p0:+.1f})   all {a0:.1f} -> {a1:.1f} s ({a1 - a0:+.1f})")


if __name__ == "__main__":
    if "--table" in sys.argv:
        with tempfile.TemporaryDirectory() as t:
            table(W.build(HERE.parents[1] / "firmware" / "main", pathlib.Path(t)))
    else:
        unittest.main()
