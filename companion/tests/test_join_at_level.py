"""31 Dec: a speaker added to music that is already playing comes in at the group's current volume. The Mac's "play it
upstairs" and "move it upstairs" while it plays in one of those rooms go by form_group: the same rule there, and only there (the
keychain's own: tests/host/test_join_at_level.py). Made-up rooms and speakers: nothing plays, no network. The Den is asked about first."""
import re
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_sonos_ask_first as first  # noqa: E402
from test_sonos_ask_first import UP, House  # noqa: E402
from test_sonos_rooms import ROOMS  # noqa: E402

OWN = {"Attic": 12, "Bunk Room": 19, "Cinema": 17, "Den": 15, "Pantry": 6}
SAYS = ("play", "resume", "move")


class Late(House):
    """no: these say no to a join that often. mute: these join, but the yes is lost. joined: at what volume each came in."""

    def __init__(self, *a, **k):
        super().__init__(*a, **k)
        self.vol, self.no, self.mute, self.joined = dict(OWN), {}, set(), []

    def __call__(self, method, url, body=None, headers=None, timeout=2.0):
        n, a = self.by_ip(re.match(r"http://([\d.]+)", url).group(1)), headers["SOAPACTION"].strip('"').split("#")[1]
        joins = a == "SetAVTransportURI" and b"x-rincon:" in body
        if joins and self.no.get(n, 0) > 0:
            self.no[n] -= 1
            self.calls.append((n, "no", {}))
            raise OSError("timed out")
        got = super().__call__(method, url, body, headers, timeout)
        if joins:
            self.joined.append((n, self.vol[n]))
            if n in self.mute:
                raise OSError("timed out")
        return got


class JoinAtLevel(first.First):
    def here(self, plays="Attic", lead=None, **cfg):
        f = Late({**{r: r for r in ROOMS}, **(lead or {})}, playing=[plays] if plays else [])
        s, t = self.go(f)
        s.cfg.update(cfg)
        self.timers = []
        s.later = lambda secs, fn: self.timers.append((secs, fn))
        return f, s, t

    def later(self):                                    # the next look, whenever that is
        self.timers.pop(0)[1]()

    def one_group(self, f, rooms=UP):
        self.assertEqual(len({f.lead[r] for r in rooms}), 1, f.lead)

    def test_the_others_come_in_at_what_plays(self):
        for say in SAYS:
            for plays in UP:
                with self.subTest((say, plays)):
                    f, s, t = self.here(plays)
                    t.t_music(say, group_name="upstairs")
                    self.assertEqual({f.lead[r] for r in UP}, {plays})
                    self.assertIn(plays, f.playing)
                    self.assertEqual(f.vol, {**OWN, **{r: OWN[plays] for r in UP}})
                    self.assertEqual(sorted(f.joined), sorted((r, OWN[plays]) for r in UP if r != plays))   # set before it joined
                    self.assertEqual((s.levels, self.timers), ({}, []))

    def test_rooms_that_play_already_keep_theirs(self):
        for say in SAYS:
            f, s, t = self.here("Attic", {"Pantry": "Attic"})   # 12 and 6: the ring shows 9
            t.t_music(say, group_name="upstairs")
            self.assertEqual((f.vol, f.joined), ({**OWN, "Bunk Room": 9}, [("Bunk Room", 9)]))

    def test_each_within_its_own_limit(self):
        f, s, t = self.here("Bunk Room")
        s.room_cap = lambda name: 4 if name == "Attic" else 25
        t.t_music("play", group_name="upstairs")
        self.assertEqual((f.vol["Attic"], f.vol["Pantry"], f.vol["Bunk Room"]), (4, 19, 19))   # the low one pulls nobody down

    def test_a_quiet_group_and_new_music_change_none(self):
        for lead in ({}, {"Pantry": "Attic"}):
            for say in SAYS:
                f, s, t = self.here(None, lead)
                t.t_music(say, group_name="upstairs")
                self.assertEqual((f.changed_volume(), f.vol), ([], OWN), (say, lead))
                self.one_group(f)
            f, s, t = self.here("Attic", lead)
            self.play(t, group_name="upstairs")                 # other music, by its name
            self.assertEqual((f.changed_volume(), f.vol), ([], OWN), lead)
            f, s, t = self.here("Attic", lead)
            t.music_find_room({"rooms": UP})   # what the keychain orders
            self.assertEqual((f.changed_volume(), f.vol), ([], OWN), lead)
        f, s, t = self.here(None)
        s.live = {f.uuid("Attic"): {"state": "playing", "uri": "x-rincon-queue:1"}}   # it did, a while ago
        t.t_music("play", group_name="upstairs")
        self.assertEqual(f.changed_volume(), [])

    def test_the_ask_first_room_goes_first(self):
        for lead, at in (({"Attic": "Den"}, 12), ({"Den": "Attic"}, 12), ({"Attic": "Den", "Pantry": "Den"}, 9)):
            for say in SAYS:
                with self.subTest((lead, say)):
                    f, s, t = self.here(next(iter(lead.values())), lead)
                    t.t_music(say, group_name="upstairs")
                    self.one_group(f)
                    self.assertEqual((f.lead["Den"], f.vol["Den"]), ("Den", OWN["Den"]))
                    self.assertNotIn("Den", f.playing)
                    self.assertIn(f.lead["Attic"], f.playing)   # what played goes on
                    self.assertEqual([f.vol[r] for r in UP], [OWN[r] if r in lead or r == "Attic" else at for r in UP])

    def test_one_that_joins_late(self):
        for tries in (1, 2, 3, 4):
            for say in SAYS:
                f, s, t = self.here()
                f.no = {"Bunk Room": tries}
                t.t_music(say, group_name="upstairs")
                for _ in range(tries):
                    self.assertEqual(f.vol["Bunk Room"], 12)    # it may come in at any time
                    self.later()
                self.assertEqual((f.lead["Bunk Room"], f.joined[-1]), ("Attic", ("Bunk Room", 12)))
                while self.timers:
                    self.later()
                self.assertEqual((f.vol["Bunk Room"], s.levels), (12, {}))

    def test_a_lost_yes_is_no_no(self):
        f, s, t = self.here()
        f.mute = {"Bunk Room"}
        t.t_music("play", group_name="upstairs")
        self.assertEqual((f.lead["Bunk Room"], f.vol["Bunk Room"], s.levels, self.timers), ("Attic", 12, {}, []))

    def test_one_that_never_joins_gets_its_own_back(self):
        for turned in (None, 8):                                # they turned it themselves meanwhile: that stays
            f, s, t = self.here()
            f.no = {"Bunk Room": 99}
            t.t_music("play", group_name="upstairs")
            self.later()
            if turned:
                f.vol["Bunk Room"] = turned
            while self.timers:
                self.later()
            self.assertEqual((f.lead["Bunk Room"], f.vol["Bunk Room"], s.levels), ("Bunk Room", turned or 19, {}))
            self.assertEqual((f.vol["Attic"], f.vol["Pantry"]), (12, 12))

    def test_turned_at_the_very_end_or_the_group_turned_between(self):
        f, s, t = self.here()
        f.no = {"Bunk Room": 99}
        t.t_music("play", group_name="upstairs")
        f.vol["Attic"] = f.vol["Pantry"] = 16                   # the group goes up: asked again at that
        self.later()
        self.assertEqual(f.vol["Bunk Room"], 16)
        while len(self.timers) > 1 or f.no["Bunk Room"] > 94:
            self.later()
        self.later()
        self.assertEqual((f.vol["Bunk Room"], self.timers), (19, []))   # its own, not what it was set to first
        f, s, t = self.here()
        f.no = {"Bunk Room": 99}
        t.t_music("play", group_name="upstairs")
        while f.no["Bunk Room"] > 94:
            self.later()
        f.vol["Bunk Room"] = 8                                  # after the last time it was asked
        self.later()
        self.assertEqual((f.vol["Bunk Room"], s.levels, self.timers), (8, {}, []))

    def test_something_else_is_asked_for(self):
        f, s, t = self.here()
        f.no = {"Bunk Room": 1}
        t.t_music("play", group_name="upstairs")
        self.assertEqual(f.vol["Bunk Room"], 12)
        s.act("pause")
        self.later()
        self.assertEqual((f.vol["Bunk Room"], s.levels), (19, {}))
        f, s, t = self.here()
        f.no = {"Bunk Room": 1}
        t.t_music("play", group_name="upstairs")
        self.play(t, group_name="upstairs")                     # new music: that room starts it at its own
        self.assertEqual((f.lead["Bunk Room"], f.vol["Bunk Room"]), (f.lead["Attic"], 19))
        while self.timers:
            self.later()
        self.assertEqual(f.vol["Bunk Room"], 19)

    def test_the_leader_is_silent_at_the_end(self):
        for came in (True, False):                              # it plays there by now, or it doesn't: the others know
            f, s, t = self.here()
            f.no = {"Bunk Room": 1}
            t.t_music("play", group_name="upstairs")
            if came:
                f.lead["Bunk Room"] = "Attic"
            f.off = {"Attic"}
            s.forming += 1
            self.later()
            self.assertEqual((f.vol["Bunk Room"], s.levels), (12 if came else 19, {}))

    def test_the_silent_tests_sound_is_no_music(self):
        f, s, t = self.here()
        s.testing = lambda: True
        s.form_group([s.zone(n) for n in UP], goes_on=True)
        self.assertEqual(f.changed_volume(), [])

    def test_an_older_request_leaves_a_newer_ones_alone(self):
        f, s, t = self.here()
        f.no = {"Bunk Room": 2}
        t.t_music("play", group_name="upstairs")
        t.t_music("play", group_name="upstairs")
        self.later()                                            # the first one's look: nothing of its own is left
        self.assertEqual((f.vol["Bunk Room"], s.levels[f.uuid("Bunk Room")]["had"]), (12, 19))
        while self.timers:
            self.later()
        self.assertEqual((f.lead["Bunk Room"], f.vol["Bunk Room"], s.levels), ("Attic", 12, {}))

    def test_stopped_meanwhile(self):
        f, s, t = self.here()
        f.off = {"Bunk Room"}                                   # it wasn't there, so it wasn't set
        t.t_music("play", group_name="upstairs")
        f.off.clear()
        f.playing.clear()
        self.later()
        self.assertEqual((f.lead["Bunk Room"], f.vol["Bunk Room"]), ("Attic", 19))

    def test_one_that_cant_be_set_stays_out(self):
        for what in ("deafvol", "no_level"):
            f, s, t = self.here()
            setattr(f, what, {"Bunk Room"})
            t.t_music("play", group_name="upstairs")
            self.assertEqual((f.lead["Bunk Room"], f.vol["Bunk Room"], f.lead["Pantry"]), ("Bunk Room", 19, "Attic"))
            getattr(f, what).clear()
            self.later()
            self.assertEqual((f.lead["Bunk Room"], f.vol["Bunk Room"]), ("Attic", 12))


for n in dir(first.First):                                      # its own tests run in their own file
    if n.startswith("test_"):
        setattr(JoinAtLevel, n, None)

if __name__ == "__main__":
    unittest.main()
