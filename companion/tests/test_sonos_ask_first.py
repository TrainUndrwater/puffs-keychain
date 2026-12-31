"""Rooms to ask about first (29 Dec: a group asks before it includes one): a group starts without them, Puffs
asks, and only a yes brings one in, at the volume of the rest. The bridge's side; the keychain's is in
tests/host/test_rooms_no_mac.py. Made-up rooms and speakers: nothing plays, no network. Here it is the Den."""
import json
import re
import sys
import threading
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_sonos_rooms as rooms  # noqa: E402
from test_sonos_rooms import ROOMS, mem, ps, puffs_tools  # noqa: E402

UP = sorted(r for r in ROOMS if r not in ("Cinema", "Den"))
ALL_UP = {r: "Attic" if r != "Cinema" else r for r in ROOMS}
MOVES = ("SetAVTransportURI", "BecomeCoordinatorOfStandaloneGroup", "DelegateGroupCoordinationTo")


def bridge_now(sonos, action="resume"):
    """The bridge's quick "play some music", its own function on these speakers."""
    src = Path(ps.__file__).with_name("puffs_bridge.py").read_text()
    part = src[src.index("def music_now("):src.index("WEATHER_WORDS = ")]
    env = {"puffs_sonos": ps, "device_text": lambda t: t}
    exec(part, env)
    return env["music_now"](sonos, action)


class House(rooms.Fake):
    def __init__(self, *a, **k):
        super().__init__(*a, **k)
        self.own, self.stuck, self.deafvol, self.no_level = set(), set(), set(), set()

    def __call__(self, method, url, body=None, headers=None, timeout=2.0):
        n = self.by_ip(re.match(r"http://([\d.]+)", url).group(1))
        a = headers["SOAPACTION"].strip('"').split("#")[1]
        args = dict(re.findall(r"<(\w+)>(.*?)</\1>", body.decode().split(f"<u:{a}", 1)[1]))
        if (a == "BecomeCoordinatorOfStandaloneGroup" and n in self.stuck) or (a == "SetVolume" and n in self.deafvol) or (a == "GetVolume" and n in self.no_level):
            self.calls.append((n, a, args))
            return 200, b"<x/>", {}
        got = super().__call__(method, url, body, headers, timeout)
        if a == "DelegateGroupCoordinationTo":
            to = self.by_uuid(args["NewCoordinator"])
            for m in [m for m in self.names if self.lead[m] == n]:
                self.lead[m] = to
            if n in self.playing:
                self.playing = self.playing - {n} | {to}
        if a == "BecomeCoordinatorOfStandaloneGroup" and n in self.own:
            self.playing.add(n)
        if a == "Play" and self.lead[n] == n:
            self.playing.add(n)
        if a in ("Pause", "Stop") and self.lead[n] == n:
            self.playing.discard(n)
        return got

    def did(self, *what, room=None):
        return [(n, a) for n, a, _ in self.calls if a in what and room in (None, n)]


class First(rooms.Base):
    def go(self, fake, first=("Den",), up=True):
        s, t = self.make(fake, {"sonos_ask_first": list(first) if first is not None else None})
        self.logs = []
        s.log = self.logs.append
        if up:
            s.define_group("upstairs", except_rooms=["Cinema"])
        s.play_entry = lambda entry, z: (self.played.append(sorted(n for n in fake.names if fake.uuid(fake.lead[n]) == z["coord"])), fake.playing.add(z["name"]))
        fake.calls.clear()
        return s, t

    def yes(self, t, said="yes"):
        t.music_heard = said
        try:
            return t.t_music("include")
        finally:
            t.music_heard = None

    def play(self, t, **k):
        return t.t_music("play_recent", query="moonlit otters", **k)

    def test_a_group_starts_without_it_and_asks(self):
        for lead in (None, ALL_UP, {**ALL_UP, **{r: "Den" for r in UP + ["Den"]}}):
            for playing in ((), set((lead or {}).values())):
                f = House(lead, playing=playing)
                f.own = {"Den"}
                s, t = self.go(f)
                said = self.play(t, group_name="upstairs")
                self.assertTrue(said.endswith("I left out the Den. Include the Den too?"), said)
                self.assertEqual((self.played, f.lead["Den"], f.changed_volume()), ([UP], "Den", []))
                self.assertNotIn("Den", f.playing)
                if lead and lead["Den"] == "Den":
                    self.assertEqual(f.did(*MOVES, room="Den")[0][1], "DelegateGroupCoordinationTo")
                self.assertIn("music: ask first: left out", self.logs)

    def test_every_way_to_say_all_of_them(self):
        for k in ({"group_name": "upstairs"}, {"room": "upstairs"}, {"except_rooms": ["cinema"]}):
            f = House(ALL_UP)
            s, t = self.go(f)
            self.play(t, **k)
            self.assertEqual((self.played, f.lead["Den"]), ([UP], "Den"), k)
        f = House({**ALL_UP, "Pantry": "Pantry"}, playing=["Attic"])
        s, t = self.go(f)
        s.select("Attic")
        self.assertIn("Include the Den too?", t.t_music("everywhere"))
        self.assertEqual((f.lead["Den"], f.lead["Pantry"], f.lead["Cinema"]), ("Den", "Attic", "Attic"))

    def test_resume_and_move(self):
        f = House(ALL_UP)
        s, t = self.go(f)
        self.assertIn("Include the Den too?", t.t_music("resume", group_name="upstairs"))
        self.assertEqual(f.lead["Den"], "Den")
        f = House({**{r: r for r in ROOMS}, "Den": "Cinema"}, playing=["Cinema"])
        f.own = {"Den"}
        s, t = self.go(f)
        s.live = {f.uuid("Cinema"): {"state": "playing"}}
        t.t_music("move", group_name="upstairs")
        self.assertEqual(f.lead["Den"], "Den")
        self.assertNotIn("Den", f.playing)

    def test_its_own_music_apart_is_left_alone(self):
        f = House(playing=["Den"])
        s, t = self.go(f)
        self.play(t, group_name="upstairs")
        self.assertEqual(f.did(*MOVES, "Pause", "Stop", room="Den"), [])
        self.assertIn("Den", f.playing)

    def test_one_that_wont_leave_never_hears_it(self):
        for lead in (ALL_UP, {**ALL_UP, **{r: "Den" for r in UP + ["Den"]}}):
            f = House(lead)
            f.stuck = {"Den"}
            s, t = self.go(f)
            self.play(t, group_name="upstairs")                # the others play, by a leader it isn't grouped with
            self.assertEqual(self.played, [UP])
            self.assertFalse(f.lead["Den"] in f.playing)
            f = House(lead)
            f.stuck = {"Den"}
            s, t = self.go(f)
            with self.assertRaisesRegex(puffs_tools.ToolError, "didn't confirm that the Den is out"):
                t.t_music("resume", group_name="upstairs")     # what is loaded there stays with that group: nothing starts
            self.assertIn("music: ask first: couldn't be taken out, nothing started", self.logs)

    def test_a_no_only_the_model_heard_is_no_answer(self):
        s, t = self.go(House())
        for heard, stays in (("what was that", True), ("no, leave it out", False)):
            self.play(t, group_name="upstairs")
            t.music_heard = heard
            t.t_music("leave_out")
            self.assertEqual(bool(s.offer), stays, heard)
            t.music_heard = None
        self.assertIn("music: ask first: no, only from the model, so it stays out", self.logs)
        self.assertIn("music: ask first: no, in their own words", self.logs)

    def test_named_or_left_out_by_name_isnt_asked(self):
        for k, den in (({"rooms": ["den", "attic"]}, True), ({"group_name": "upstairs", "rooms": ["den"]}, True), ({"room": "den"}, True),
                       ({"except_rooms": ["den", "cinema"]}, False)):
            f = House()
            s, t = self.go(f)
            t.music_heard = "in the den" if k == {"room": "den"} else None
            self.assertNotIn("Include", self.play(t, **k))
            self.assertEqual("Den" in self.played[0], den, k)
            self.assertIsNone(s.offer)

    # 29 Dec: a room named along with the group is a yes to it
    IN = ("upstairs including {}", "everywhere including the {}", "upstairs and the {}", "upstairs, {} too", "all speakers, even the {}",
          "everywhere with the {}", "upstairs but also the {}", "Upstairs. And the {} as well.")
    OUT = ("upstairs but not the {}", "everywhere except the {}", "upstairs without the {}", "everywhere, not even the {}", "upstairs without including the {}")

    def test_included_or_left_out_in_their_own_words(self):
        for phrases, den in ((self.IN, True), (self.OUT, False)):
            for said in (p.format("den") for p in phrases):
                up = said.lower().startswith("up")
                want = sorted(set(UP) | ({"Den"} if den else set()) | (set() if up else {"Cinema"}))
                right = {"group_name": "upstairs"} if up else {"room": "everywhere"}
                for k in (right, {"room": said}, {"group_name": said}, {**right, ("rooms" if den else "except_rooms"): ["den"]},
                          *([{"rooms": ["upstairs" if up else "everywhere", "den"]}] if den else [])):
                    for lead in (None, ALL_UP, {**ALL_UP, **{r: "Den" for r in UP + ["Den"]}}):   # apart, in the group, its leader
                        f = House(lead, playing=set((lead or {}).values()))
                        f.own = {"Den"}
                        s, t = self.go(f)
                        t.music_heard = "play moonlit otters " + said
                        self.assertNotIn("Include", self.play(t, **k), (said, k))
                        self.assertEqual((self.played, s.offer, f.changed_volume()), ([want], None, []), (said, k, lead))
                        if not den:
                            self.assertNotIn("Den", f.playing, (said, k, lead))

    def test_included_in_everywhere_and_resume(self):
        for said, den in (("everywhere including the den", True), ("everywhere except the den", False)):
            for k in ({}, {"rooms": ["den"]} if den else {"except_rooms": ["den"]}):
                f = House({**{r: r for r in ROOMS}}, playing=["Attic"])
                s, t = self.go(f)
                s.select("Attic")
                t.music_heard = "play this " + said
                self.assertNotIn("Include", t.t_music("everywhere", **k))
                self.assertEqual((f.lead["Den"] == "Attic", f.lead["Cinema"]), (den, "Attic"), (said, k))
            for lead in (ALL_UP, {**ALL_UP, "Den": "Den"}):                # Play on what is loaded there, no room passed on
                f = House(lead)
                s, t = self.go(f)
                s.select("Attic")
                t.music_heard = "play music " + said
                self.assertNotIn("Include", t.t_music("resume"))
                self.assertEqual(f.lead["Den"] == f.lead["Attic"], den, (said, lead))

    # 29 Dec, 4 PM: the model passes on only the room to ask about first. Their own words decide
    def test_only_that_room_passed_on(self):
        asks = (None, "", "play some jazz", "play it in my room", "play the den tapes", "not the attic, the den", "play in the den, no", "don't play country in the den")
        noes = ("not in the den", "don\u2019t play it in the den", "leave the den out", "anywhere but the den")
        for action in ("play_recent", "resume", "next", "previous", "move", "find"):
            def go(heard, **k):
                f = House(playing=["Attic"] if action == "move" else [])
                s, t = self.go(f)
                s.loaded = lambda c, live: True
                s.live = {f.uuid("Attic"): {"state": "playing"}} if action == "move" else {}
                t.music_heard = heard
                q = {"query": "moonlit otters"} if action in ("play_recent", "find") else {}
                return f, s, t, (lambda **k: t.music_find_room({**q, **k})) if action == "find" else (lambda **k: t.t_music(action, **q, **k))  # noqa: B023
            for heard in asks + noes:
                for k in ({"room": "den"}, {"rooms": ["den"]}, {"room": "the Den"}):
                    f, s, t, do = go(heard)
                    with self.assertRaisesRegex(puffs_tools.ToolError, "said no to the Den" if heard in noes else "only the Den", msg=(action, heard, k)):
                        do(**k)
                    self.assertEqual((self.played, f.did(*MOVES, "Play", "Next", "Previous")), ([], []), (action, heard, k))
            f, s, t, do = go("play jazz, not too loud, in the den")
            do(room="den")                                                # named: as before
            f, s, t, do = go("play some jazz")
            with self.assertRaises(puffs_tools.ToolError):
                do(room="den")
            t.music_heard = "Yes, please."                                # to "do you mean the Den?"
            do(room="den")
            for later, heard in ((0, "yes, but not there"), (200, "yes")):   # not a yes to it, or long after
                f, s, t, do = go("play some jazz")
                with self.assertRaises(puffs_tools.ToolError):
                    do(room="den")
                s.clock = lambda now=s.clock() + later: now
                t.music_heard = heard
                with self.assertRaises(puffs_tools.ToolError):
                    do(room="den")

    def test_only_that_room_but_they_said_a_group_without_it(self):
        for said, want in (("play jazz upstairs, not in the den", UP), ("leave the den out and play it upstairs", UP), ("everywhere but the den", sorted(UP + ["Cinema"]))):
            for lead in (None, ALL_UP, {**ALL_UP, **{r: "Den" for r in UP + ["Den"]}}):
                f = House(lead)
                f.own = {"Den"}
                s, t = self.go(f)
                t.music_heard = said
                self.assertNotIn("Include", self.play(t, room="den"))
                self.assertEqual((self.played, "Den" in f.playing), ([want], False), (said, lead))
        f = House()
        s, t = self.go(f)
        t.music_heard = "not upstairs and not in the den"
        with self.assertRaises(puffs_tools.ToolError):
            self.play(t, room="den")
        self.assertEqual(self.played, [])

    def test_only_that_room_what_already_plays_goes_on(self):
        f = House(playing=["Den"])
        s, t = self.go(f)
        t.music_heard = "next song"
        t.t_music("next", room="den")
        self.assertEqual(f.did("Next"), [("Den", "Next")])
        t.t_music("pause", room="den")                                    # never held up
        self.assertNotIn("Den", f.playing)

    def test_a_group_in_the_wrong_field_is_never_one_room(self):
        for k, want in (({"room": "upstairs", "except_rooms": ["pantry"]}, ["Attic", "Bunk Room"]), ({"room": "upstairs", "rooms": ["cinema"]}, sorted(UP + ["Cinema"])),
                        ({"room": "attic and pantry"}, ["Attic", "Pantry"]), ({"room": "everywhere but the cinema"}, UP)):
            s, t = self.go(House())
            self.play(t, **k)
            self.assertEqual(self.played, [want], k)
        s, t = self.go(House())
        with self.assertRaisesRegex(puffs_tools.ToolError, "no room called garage"):   # it would play where they said not to
            self.play(t, room="upstairs but not the garage")
        self.assertEqual(self.played, [])

    def test_a_group_spelled_out_by_the_model_is_still_a_group(self):
        f = House()
        s, t = self.go(f)
        t.music_heard = "play moonlit otters upstairs"
        self.assertIn("Include the Den too?", self.play(t, rooms=["attic", "bunk room", "den", "pantry"]))
        self.assertEqual(self.played, [UP])

    def test_not_set_or_not_seen_starts_no_group(self):
        for first, why in ((None, "isn't set up"), (["Den", "Shed"], "can't be seen")):
            f = House(ALL_UP)
            s, t = self.go(f, first)
            with self.assertRaisesRegex(puffs_tools.ToolError, why):
                self.play(t, group_name="upstairs")
            self.assertEqual((self.played, f.did(*MOVES)), ([], []))
            t.music_heard = "in the den"
            self.play(t, room="den")
            self.assertEqual(len(self.played), 1)
        for bad in ("Den", [1], [""], ["a|b"]):
            s.cfg["sonos_ask_first"] = bad
            self.assertIsNone(s.ask_first_line(), bad)
        s.cfg["sonos_ask_first"] = ["Den", " Loft "]
        self.assertEqual(s.ask_first_line(), "Den|Loft")
        s.cfg["sonos_ask_first"] = []
        self.assertEqual(s.ask_first_line(), "")

    def test_yes_brings_it_in_at_the_groups_volume(self):
        for den, others in ((40, 20), (12, 20), (30, 0)):
            f = House()
            s, t = self.go(f)
            self.play(t, group_name="upstairs")
            f.vol = {**{r: others for r in ROOMS}, "Pantry": others + 5, "Den": den}
            up = [f.vol[r] for r in ROOMS if f.lead[r] == f.lead["Attic"]]
            want = round(sum(up) / len(up))
            f.calls.clear()
            self.assertIn("plays along now", self.yes(t))
            self.assertEqual((f.lead["Den"], f.vol["Den"]), (f.lead["Attic"], want))
            self.assertEqual([a for _, a in f.did("SetVolume", "SetAVTransportURI")], ["SetVolume", "SetAVTransportURI"])
            self.assertEqual(f.did("SetMute"), [])

    def test_a_volume_that_isnt_sure_or_music_that_stopped(self):
        for bad, room in (("deafvol", "Den"), ("no_level", "Den")):
            f = House()
            s, t = self.go(f)
            self.play(t, group_name="upstairs")
            f.vol["Den"] = 40
            setattr(f, bad, {room})
            self.assertIn("couldn't be checked", self.yes(t))
            self.assertEqual(f.lead["Den"], "Den")
        f = House()
        s, t = self.go(f)
        self.play(t, group_name="upstairs")
        f.playing.clear()
        f.calls.clear()
        self.assertIn("has stopped", self.yes(t))
        self.assertEqual(f.did(*MOVES, "SetVolume", "Play"), [])

    def test_no_and_no_answer(self):
        for how in ("no", "late", "another"):
            f = House()
            s, t = self.go(f)
            self.play(t, group_name="upstairs")
            if how == "no":
                self.assertIn("stays out", t.t_music("leave_out"))
            elif how == "late":
                s.offer["at"] -= ps.OFFER_S + 1
            else:
                self.play(t, room="attic")
            f.calls.clear()
            self.assertIn("Nothing changed", self.yes(t))
            self.assertEqual((f.lead["Den"], f.did(*MOVES)), ("Den", []))
        self.assertFalse([x for x in self.logs if "ask first" in x and any(r in x for r in ROOMS)])   # never a name

    def test_recent_never_brings_it_along(self):
        f = House()
        s, t = self.go(f)
        s.state["recents"][0].update(room="Attic", room_uuid=f.uuid("Attic"), group=[{"name": n, "uuid": f.uuid(n)} for n in ("Attic", "Den", "Pantry")])
        s.play_recent(rid="r1")
        self.assertEqual(self.played, [["Attic", "Pantry"]])
        s.state["recents"][0].update(room="Den", room_uuid=f.uuid("Den"), group=[])
        s.select("Pantry")
        s.play_recent(rid="r1")
        self.assertNotIn("Den", self.played[-1])

    # ---- no room said (29 Dec): the group as it is
    def here(self, lead, playing=(), pick="Attic", first=("Den",), loaded=True):
        f = House(lead, playing=playing)
        s, t = self.go(f, first)
        s.select(pick)
        s.loaded = lambda c, live: loaded and f.lead[c["name"]] == f.lead[pick]
        f.calls.clear()
        return f, s, t

    def test_no_room_and_it_plays_there_already(self):
        for lead in (ALL_UP, {**ALL_UP, **{r: "Den" for r in UP + ["Den"]}}):
            f, s, t = self.here(lead, playing=[lead["Attic"]])
            for how in ("resume", "play_recent"):
                said = self.play(t) if how == "play_recent" else t.t_music("resume")
                self.assertNotIn("Include", said)
                self.assertEqual((f.lead["Den"], f.did(*MOVES)), (f.lead["Attic"], []), how)

    def test_no_room_and_nothing_plays(self):
        for lead in (ALL_UP, {**ALL_UP, **{r: "Den" for r in UP + ["Den"]}}):
            for how in ("resume", "play_recent", "fast"):
                f, s, t = self.here(lead)
                f.own = {"Den"}
                s.state["recents"][0].update(room="Attic", room_uuid=f.uuid("Attic"), group=[])
                said = self.play(t) if how == "play_recent" else t.t_music("resume") if how == "resume" else bridge_now(s)[0]
                self.assertTrue(said.endswith("I left out the Den. Include the Den too?"), said)
                self.assertEqual((f.lead["Den"], sorted(n for n in ROOMS if f.lead[n] == f.lead["Attic"])), ("Den", UP), how)
                self.assertNotIn("Den", f.playing)
                f.playing.add(f.lead["Attic"])
                self.assertIn("plays along now", self.yes(t))
                self.assertEqual(f.lead["Den"], f.lead["Attic"])

    def test_no_room_and_it_is_that_room_alone(self):
        for how in ("resume", "play_recent"):
            f, s, t = self.here(None, pick="Den")
            s.state["recents"][0].update(room="Den", room_uuid=f.uuid("Den"), group=[])
            with self.assertRaisesRegex(puffs_tools.ToolError, "only the Den"):
                self.play(t) if how == "play_recent" else t.t_music("resume")
            self.assertEqual((self.played, f.did(*MOVES, "Play")), ([], []))
            self.assertEqual(bridge_now(s)[0], "Should I play in the Den?")
            t.music_heard = "Yes please."                              # to just that question
            self.play(t, room="den")
            self.assertEqual(self.played, [["Den"]])

    def test_no_room_and_it_wont_leave_or_no_list(self):
        for stuck, first, why in (({"Den"}, ("Den",), "didn't confirm"), (set(), None, "isn't set up")):
            f, s, t = self.here(ALL_UP, first=first)
            f.stuck = stuck
            with self.assertRaisesRegex(puffs_tools.ToolError, why):
                t.t_music("resume")
            self.assertEqual(f.did("Play"), [])

    def test_resume_in_one_other_room(self):   # "play" there goes on with that room's group
        for lead in (ALL_UP, {**ALL_UP, **{r: "Den" for r in UP + ["Den"]}}):
            f, s, t = self.here(lead, pick="Cinema")
            f.own = {"Den"}
            s.loaded = lambda c, live: True
            self.assertIn("Include the Den too?", t.t_music("resume", room="pantry"))
            self.assertEqual((f.lead["Den"], sorted(n for n in ROOMS if f.lead[n] == f.lead["Pantry"])), ("Den", UP))
            acts = f.did("DelegateGroupCoordinationTo", "BecomeCoordinatorOfStandaloneGroup", "AddURIToQueue", "SetAVTransportURI", "Play")
            hand = [("Den", "DelegateGroupCoordinationTo")] if lead["Den"] == "Den" else []      # first: the queue stays with the others
            self.assertEqual(acts, hand + [("Den", "BecomeCoordinatorOfStandaloneGroup"), (f.lead["Pantry"], "Play")])
            f, s, t = self.here(lead, pick="Cinema")
            s.loaded = lambda c, live: True
            t.music_heard = "resume in the den"
            self.assertNotIn("Include", t.t_music("resume", room="den"))          # that room itself, by its name
            self.assertEqual(f.did(*MOVES), [])
            f, s, t = self.here(lead, pick="Cinema", playing=[lead["Attic"]])
            s.loaded = lambda c, live: True
            self.assertNotIn("Include", t.t_music("resume", room="pantry"))       # it plays already
            self.assertEqual(f.did(*MOVES), [])
            f, s, t = self.here(lead, pick="Cinema")
            f.stuck = {"Den"}
            s.loaded = lambda c, live: True
            with self.assertRaisesRegex(puffs_tools.ToolError, "didn't confirm"):
                t.t_music("resume", room="pantry")
            self.assertEqual(f.did("Play"), [])

    def test_next_and_previous_in_a_quiet_group_are_a_start(self):
        for lead in (ALL_UP, {**ALL_UP, **{r: "Den" for r in UP + ["Den"]}}):
            for action, a in (("next", "Next"), ("previous", "Previous"), ("fast", "Next")):
                for room in ("", "pantry", "upstairs")[:1 if action == "fast" else 3]:
                    do = lambda: bridge_now(s, "next")[0] if action == "fast" else t.t_music(action, room=room)  # noqa: E731, B023
                    f, s, t = self.here(lead)
                    f.own = {"Den"}
                    self.assertTrue(do().endswith("Include the Den too?"), (action, room))
                    self.assertEqual((f.lead["Den"], sorted(n for n in ROOMS if f.lead[n] == f.lead["Attic"])), ("Den", UP))
                    self.assertNotIn("Den", f.playing)
                    self.assertEqual(f.did("Next", "Previous"), [(f.lead["Attic"], a)])   # after it left
                    self.assertEqual(f.calls.index(next(c for c in f.calls if c[1] == a)) > max(i for i, c in enumerate(f.calls) if c[1] in MOVES), True)
                    f, s, t = self.here(lead, playing=[lead["Attic"]])
                    self.assertNotIn("Include", do())                      # it plays: only the song changes
                    self.assertEqual(f.did(*MOVES), [])
                f, s, t = self.here(lead)
                f.stuck = {"Den"}
                if action != "fast":
                    with self.assertRaisesRegex(puffs_tools.ToolError, "didn't confirm"):
                        t.t_music(action)
                    self.assertEqual(f.did("Next", "Previous"), [])
        f, s, t = self.here(ALL_UP)
        t.music_heard = "next song in the den"
        self.assertNotIn("Include", t.t_music("next", room="den"))     # by its name

    def test_the_same_again_and_a_new_lead_never_bring_it_back(self):
        f, s, t = self.here({**ALL_UP, **{r: "Den" for r in UP + ["Den"]}})
        for _ in range(3):
            self.play(t, group_name="upstairs")
            f.playing.clear()
            t.t_music("resume")
            f.playing.clear()
            self.assertEqual(f.lead["Den"], "Den")
            s.form_group([s.zone(n) for n in UP])
            self.assertEqual(f.lead["Den"], "Den")
        self.assertEqual(f.did("SetAVTransportURI", room="Den"), [])

    def test_a_tap_on_the_group_on_screen_stays_as_it_is(self):
        f, s, t = self.here(ALL_UP)
        s.play_recent(rid="r1", room="Attic")                          # Puffs names the room on screen
        s.act("play")
        self.assertEqual((f.lead["Den"], f.did(*MOVES[1:])), ("Attic", []))
        f.playing.clear()
        s.play_recent(rid="r1")                                        # none picked: as by voice, and it says so to nobody
        self.assertEqual(f.lead["Den"], "Den")

    def test_in_a_call_the_keychain_is_told_and_asks(self):
        f = House(ALL_UP)
        s, t = self.go(f)
        finder, sent = mem.Finder(), []
        finder.on = True

        def tell(**k):
            sent.append(k)
            got = k.get("find") or k.get("include")
            threading.Thread(target=finder.answer, args=(b'{"id": "%s", "text": "Not playing yet. Include the Den too?"}' % got["id"].encode(),)).start()
        about = type("A", (), {"eid": "", "cameras": None})()
        c = mem.CallTools(t, about, {}, tell, finder=finder)
        c.said = (1, "play moonlit otters upstairs")
        out, bad = c._act("music", {"action": "play_recent", "query": "moonlit otters", "group_name": "upstairs", "kind": "playlist"})
        self.assertFalse(bad, out)
        self.assertEqual((sent[0]["find"]["left"], f.lead["Den"]), ("Den", "Den"))
        self.assertEqual(out.count("Include the Den too?"), 1)
        f.calls.clear()
        c.said = (2, "yes")
        c._act("music", {"action": "include"})
        self.assertEqual({k: v for k, v in sent[1]["include"].items() if k != "id"}, {"yes": True, "own": True})
        self.assertEqual(f.calls, [])                    # the keychain does it, once the music plays
        c._act("music", {"action": "play_recent", "query": "moonlit otters", "room": "attic", "kind": "playlist"})
        self.assertNotIn("left", sent[2]["find"])
        c._act("music", {"action": "include"})           # no room said: the keychain asked by itself, so it hears the answer
        self.assertEqual({k: v for k, v in sent[3]["include"].items() if k != "id"}, {"yes": True, "said": "yes"})   # and looks for it in their words

    def test_play_said_goes_on_with_what_was_asked_for(self):      # 30 Dec: it started the old queue
        for answer, old in (("The music they asked for is starting already.", False), ("none", True)):
            for args, said, asked in (({}, "play", True), ({"room": "attic"}, "hit play", True), ({"room": "attic"}, "play in the attic", False)):
                f = House()
                s, t = self.go(f)
                s.loaded = lambda c, live: True
                finder, sent = mem.Finder(), []
                finder.on = finder.goes_on = True

                def tell(**k):
                    if "go_on" not in k:             # the card of what plays now
                        return
                    sent.append(k)
                    threading.Thread(target=finder.answer, args=(json.dumps({"id": k["go_on"], "text": answer}).encode(),)).start()
                c = mem.CallTools(t, type("A", (), {"eid": "", "cameras": None})(), {}, tell, finder=finder)
                c.said = (1, said)
                out, bad = c._act("music", {"action": "resume", **args})
                self.assertFalse(bad, out)
                self.assertEqual((bool(sent), bool(f.did("Play"))), (asked, old or not asked), (answer, said))
        f = House()                                                     # a keychain that doesn't take it yet: as before
        s, t = self.go(f)
        s.loaded = lambda c, live: True
        finder.goes_on = False
        c = mem.CallTools(t, type("A", (), {"eid": "", "cameras": None})(), {}, None, finder=finder)
        c._tell = lambda **k: None
        c.said = (1, "play")
        c._act("music", {"action": "resume"})
        self.assertTrue(f.did("Play"))

    def test_play_said_in_a_talk_too(self):
        f = House()
        s, t = self.go(f)
        s.loaded = lambda c, live: True
        t.music_heard, t.music_lately = "play", True
        self.assertIn("on its way", t.t_music("resume"))
        self.assertEqual((f.calls, t.music_go_on), ([], True))
        t.music_lately = False
        t.t_music("resume")
        self.assertTrue(f.did("Play"))

    def test_a_yes_only_the_model_heard_lets_nobody_in(self):
        for said in (None, "", "nice song", "is the den asleep"):
            f = House()
            s, t = self.go(f)
            self.play(t, group_name="upstairs")
            f.calls.clear()
            self.assertIn("Ask once more, exactly: Include the Den too?", self.yes(t, said))
            self.assertIn("Include the Den too?", t.music_said)
            self.assertIn("stays out", self.yes(t, said))
            self.assertEqual((f.lead["Den"], f.did(*MOVES), s.offer), ("Den", [], None))
        for said in ("yes", "include the den"):
            f = House()
            s, t = self.go(f)
            self.play(t, group_name="upstairs")
            self.yes(t, "hm")
            self.assertIn("plays along now", self.yes(t, said))


if __name__ == "__main__":
    unittest.main()
