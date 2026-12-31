"""31 Dec: a speaker added to music that is already playing comes in at the group's current volume. "Play it upstairs"
while it plays in one of those rooms brings the others in by sd_form and sd_join_step: the same rule there, and only there. Not for new
music, not where nothing plays, never for a room that plays already. The real sonos_direct.c and music.c against a made-up home."""
import pathlib
import tempfile
import unittest

import start_world as W

FW = W.HERE.parents[1] / "firmware/main"
OWN = {"Attic": 31, "Bunk Room": 45, "Cinema": 50, "Den": 38, "Loft": 22, "Pantry": 9}
UP = ("Attic", "Bunk Room", "Loft", "Pantry")          # upstairs without the ask-first room


class JoinAtLevel(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.so = W.build(FW, pathlib.Path(cls.tmp.name))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def go(self, plays="Attic", lead=None, kind="all is well", seed=0, change=None, plain=True, **k):
        w = W.world(kind, seed)
        w.stopped = w.nothing = 0
        w.lead = {**{r: r for r in W.ROOMS}, **(lead or {})}
        for r, q in w.q.items():
            q["state"] = "PLAYING" if r == plays else "STOPPED"
        w.vol, w.turned, w.plain, w.limits = dict(OWN), [], plain, "100"
        w.den_was = w.sounds("Den")
        if change:
            change(w)
        w.run(self.so, **k)
        self.assertFalse(w.den_joined)
        return w

    def level(self, w, rooms, v, why=""):
        self.assertEqual({r: w.vol[r] for r in rooms}, {r: v for r in rooms}, (why, w.turned, w.log))

    def before_it_joined(self, w):                          # each volume is set while that room is still apart
        for t, r, v, lead in w.turned:
            self.assertNotEqual(lead, w.lead["Attic"], (t, r, v, w.turned))

    def test_the_others_come_in_at_what_plays(self):
        for plays in UP:                                    # the wired one, the loudest, the quietest
            with self.subTest(plays):
                w = self.go(plays)
                self.assertEqual({w.lead[r] for r in UP}, {plays}, w.log)
                self.assertEqual(w.q[plays]["state"], "PLAYING")
                self.level(w, UP, OWN[plays])
                self.assertEqual({r for _, r, _, _ in w.turned}, set(UP) - {plays})
                self.before_it_joined(w)
                self.assertEqual((w.vol["Den"], w.vol["Cinema"]), (OWN["Den"], OWN["Cinema"]))

    def test_rooms_that_play_already_keep_theirs(self):
        w = self.go("Attic", {"Pantry": "Attic"})           # 31 and 9: the ring shows 20
        self.assertEqual({w.lead[r] for r in UP}, {"Attic"}, w.log)
        self.assertEqual((w.vol["Attic"], w.vol["Pantry"]), (31, 9))
        self.level(w, ("Bunk Room", "Loft"), 20)
        self.assertEqual({r for _, r, _, _ in w.turned}, {"Bunk Room", "Loft"})

    def test_each_within_its_own_limit(self):
        def change(w):
            w.limits = "100;Loft=12"
        w = self.go("Bunk Room", change=change)
        self.assertEqual((w.vol["Loft"], w.vol["Attic"], w.vol["Pantry"], w.vol["Bunk Room"]), (12, 45, 45, 45), w.turned)   # and it pulls nobody down
        self.assertEqual({w.lead[r] for r in UP}, {"Bunk Room"})

    def test_all_get_what_it_was_at_before_the_first(self):     # one with a low limit is in first, and takes the average down
        w = self.go("Attic", {"Pantry": "Attic"}, change=lambda w: setattr(w, "limits", "100;Bunk Room=5"))
        self.assertEqual((w.vol["Bunk Room"], w.vol["Loft"]), (5, 20), w.turned)

    def test_one_that_played_and_dropped_out_keeps_its_own(self):
        def change(w):
            w.join_no["Loft"] = 2                               # (so they are still at it)
            def leaves():
                w.lead["Pantry"] = "Pantry"
                w.q["Pantry"]["state"] = "STOPPED"
            w.todo.append((3300, leaves))
        w = self.go("Attic", {"Pantry": "Attic"}, change=change)
        self.assertEqual((w.lead["Pantry"], w.vol["Pantry"]), ("Attic", 9), (w.turned, w.log))
        self.assertTrue(any(r == "Pantry" and a == "SetAVTransportURI" for _, r, a in w.calls), w.calls)

    def test_a_quiet_group_and_new_music_change_none(self):
        for plays, state, plain in ((None, None, True), ("Attic", "PAUSED_PLAYBACK", True), ("Attic", None, False), (None, None, False), ("Den", None, False), ("Cinema", None, True)):
            for lead in ({}, {"Pantry": "Attic"}):
                for kind in ("all is well", "rooms join late"):
                    with self.subTest((plays, state, plain, lead, kind)):
                        def change(w):
                            if state:
                                w.q[plays]["state"] = state
                        w = self.go(plays, lead, kind, change=change, plain=plain)
                        self.assertEqual((w.turned, w.vol), ([], OWN), w.log)
                        self.assertEqual(len({w.lead[r] for r in UP}), 1, w.log)

    def test_the_ask_first_room_goes_first(self):
        for lead, at in (({"Attic": "Den"}, 31), ({"Den": "Attic"}, 31), ({"Attic": "Den", "Pantry": "Den"}, 20), ({"Den": "Loft"}, 22)):
            with self.subTest(lead):
                head = next(iter(lead.values()))
                w = self.go(head, lead)
                there = {r for r in UP if lead.get(r, r) == head}
                self.assertNotIn(w.lead["Den"], {w.lead[r] for r in UP}, w.log)
                self.assertEqual(w.vol["Den"], OWN["Den"])      # not touched: it is out, and quiet
                self.assertFalse(w.sounds("Den"))
                self.assertEqual(len({w.lead[r] for r in UP}), 1, w.log)
                self.assertTrue(w.sounds("Attic"))              # what played goes on
                self.assertEqual({r: w.vol[r] for r in there}, {r: OWN[r] for r in there})
                self.level(w, set(UP) - there, at, lead)

    def test_rooms_that_join_late(self):
        for ms in (1000, 4000, 8000, 11000):
            for no in (0, 2):
                with self.subTest((ms, no)):
                    def change(w):
                        w.join_ms.update({"Loft": ms, "Bunk Room": ms // 2})
                        w.join_no["Loft"] = no
                    w = self.go(change=change)
                    self.assertEqual({w.lead[r] for r in UP}, {"Attic"}, w.log)
                    self.level(w, UP, 31)
                    self.before_it_joined(w)

    def test_one_that_never_joins_gets_its_own_back(self):
        def change(w):
            w.join_no["Bunk Room"] = 99
        w = self.go(change=change)
        self.assertEqual((w.lead["Bunk Room"], w.vol["Bunk Room"]), ("Bunk Room", 45), (w.turned, w.log))
        self.level(w, ("Attic", "Loft", "Pantry"), 31)
        self.assertEqual([v for _, r, v, _ in w.turned if r == "Bunk Room"], [31, 45])   # once down, once back

    def test_somebodys_own_turn_stays(self):                    # it was set, didn't come, and they turned it themselves
        def change(w):
            w.join_no["Bunk Room"] = 99
            w.todo.append((8000, lambda: w.vol.update({"Bunk Room": 17})))
        w = self.go(change=change)
        self.assertEqual(w.vol["Bunk Room"], 17, w.turned)

    def test_stopped_meanwhile(self):                           # who comes after that comes in as it is
        def change(w):
            w.join_no["Bunk Room"] = 99
            w.off = {"Loft"}
            w.todo += [(6000, lambda: w.q["Attic"].update(state="PAUSED_PLAYBACK")), (6500, w.off.clear)]
        w = self.go(change=change)
        self.assertEqual((w.lead["Loft"], w.vol["Loft"]), ("Attic", OWN["Loft"]), (w.turned, w.log))
        self.assertEqual(w.vol["Bunk Room"], OWN["Bunk Room"])

    def test_something_else_is_asked_for(self):                 # it isn't asked in any more, so its volume goes back at once
        def change(w):
            w.join_no["Bunk Room"] = 99
        w = self.go(change=change, rest=3000, after=lambda w, c: (w.vol["Bunk Room"], c.sd_join_stop(), w.vol["Bunk Room"])[::2])
        self.assertEqual(w.went, (31, 45), w.turned)

    def test_on_bad_wifi_nobody_comes_in_louder(self):
        seen = [0]
        for kind in W.KINDS:
            for seed in range(25):
                with self.subTest((kind, seed)):
                    joined = []
                    def change(w):
                        join = w.join
                        def j(r, to):
                            if w.sounds(to) and w.lead[r] != to:
                                joined.append((r, w.vol[r]))
                            join(r, to)
                        w.join = j
                    w = self.go(kind=kind, seed=seed, change=change, rest=150000, after=lambda w, c: list(joined))
                    self.assertEqual(w.vol["Attic"], 31)
                    seen[0] += len(w.went)
                    if w.lead["Attic"] != "Attic" or not w.sounds("Attic"):
                        continue                                # (its leader didn't answer: another one leads)
                    for r, v in w.went:
                        self.assertLessEqual(v, 31, (r, w.turned, w.log))
                    for r in set(UP) - w.off:
                        self.assertIn(w.vol[r], (31,) if w.lead[r] == "Attic" else (31, OWN[r]), (r, w.lead, w.turned, w.log))
        self.assertGreater(seen[0], 300)


if __name__ == "__main__":
    unittest.main()
