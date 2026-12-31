"""Several rooms by voice (27 Dec: a request for a named group of rooms, all but one, got "I can't
group", and one speaker named alone then played with its whole big group). Pretend speakers only: made-up rooms,
no network, nothing plays."""
import json
import re
import sys
import tempfile
import types
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_live_memory as mem  # noqa: E402
import puffs_sonos as ps  # noqa: E402
import puffs_tools  # noqa: E402

ROOMS = ["Attic", "Bunk Room", "Cinema", "Den", "Pantry"]


class Fake:
    """Speakers that keep their groups: name -> coordinator name. Records every call."""

    def __init__(self, lead=None, off=(), playing=()):
        self.names = list(ROOMS)
        self.lead = dict(lead or {n: n for n in self.names})
        self.off = set(off)            # listed by the others, but don't answer
        self.playing = set(playing)    # coordinators playing something
        self.vol = {n: 20 for n in self.names}
        self.calls = []

    def ip(self, n):
        return f"10.7.7.{self.names.index(n) + 10}"

    def by_ip(self, ip):
        return next(n for n in self.names if self.ip(n) == ip)

    def uuid(self, n):
        return "RINCON_" + n.replace(" ", "").upper()

    def by_uuid(self, u):
        return next(n for n in self.names if self.uuid(n) == u)

    def topology(self):
        groups = {}
        for n in self.names:
            groups.setdefault(self.lead[n], []).append(n)
        xml = "".join(f'<ZoneGroup Coordinator="{self.uuid(c)}" ID="{c}">' + "".join(
            f'<ZoneGroupMember UUID="{self.uuid(n)}" Location="http://{self.ip(n)}:1400/x.xml" ZoneName="{n}"/>'
            for n in ns) + "</ZoneGroup>" for c, ns in groups.items())
        return f"<ZoneGroupState><ZoneGroups>{xml}</ZoneGroups></ZoneGroupState>"

    def __call__(self, method, url, body=None, headers=None, timeout=2.0):
        ip = re.match(r"http://([\d.]+)", url).group(1)
        n = self.by_ip(ip)
        action = headers["SOAPACTION"].strip('"').split("#")[1]
        args = dict(re.findall(r"<(\w+)>(.*?)</\1>", body.decode().split(f"<u:{action}", 1)[1]))
        if n in self.off:
            raise OSError("timed out")
        self.calls.append((n, action, args))
        out = {}
        if action == "GetZoneGroupState":
            out = {"ZoneGroupState": self.topology()}
        elif action == "SetAVTransportURI" and args["CurrentURI"].startswith("x-rincon:"):
            to = self.by_uuid(args["CurrentURI"][9:])
            if self.lead[n] == n:   # a leader that joins hands its own followers on to one of them
                rest = [m for m in self.names if self.lead[m] == n and m != n]
                for m in rest:
                    self.lead[m] = rest[0]
            self.lead[n] = to
        elif action == "BecomeCoordinatorOfStandaloneGroup":
            if self.lead[n] == n:
                rest = [m for m in self.names if self.lead[m] == n and m != n]
                for m in rest:
                    self.lead[m] = rest[0]
                if rest and n in self.playing:
                    self.playing.add(rest[0])
            self.lead[n] = n
        elif action == "GetTransportInfo":
            out = {"CurrentTransportState": "PLAYING" if self.lead[n] in self.playing else "STOPPED"}
        elif action == "GetMediaInfo":
            out = {"CurrentURI": f"x-rincon-queue:{self.uuid(n)}#0", "CurrentURIMetaData": ""}
        elif action == "GetVolume":
            out = {"CurrentVolume": str(self.vol[n])}
        elif action == "GetGroupVolume":
            g = [m for m in self.names if self.lead[m] == n]
            out = {"CurrentVolume": str(round(sum(self.vol[m] for m in g) / len(g)))}
        elif action == "GetMute":
            out = {"CurrentMute": "0"}
        elif action == "SetVolume":
            self.vol[n] = int(args["DesiredVolume"])
        elif action == "GetTransportSettings":
            out = {"PlayMode": "NORMAL"}
        elif action == "Browse":
            out = {"Result": ps.DIDL_OPEN + "</DIDL-Lite>", "TotalMatches": "1", "NumberReturned": "0"}
        resp = "".join(f"<{k}>{v.replace('&', '&amp;').replace('<', '&lt;')}</{k}>" for k, v in out.items())
        return 200, (f'<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body>'
                     f'<u:{action}Response xmlns:u="x">{resp}</u:{action}Response></s:Body></s:Envelope>').encode(), {}

    def groups(self):
        return {c: sorted(n for n in self.names if self.lead[n] == c) for c in set(self.lead.values())}

    def changed_volume(self):
        return [c for c in self.calls if c[1] in ("SetVolume", "SetGroupVolume", "SetRelativeVolume")]

    def touched(self, n):
        return [c for c in self.calls if c[0] == n and c[1] not in ("GetZoneGroupState",)]


RECENT = {"title": "Moonlit Otters", "uri": "x-rincon-cpcontainer:1006206cplaylist%3apl.x?sid=204&flags=8300&sn=2",
          "meta": "", "kind": "playlist", "service": "apple", "id": "r1", "t": 1}


class Base(unittest.TestCase):
    def make(self, fake, cfg=None):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.state = Path(self.tmp.name) / "music.json"
        self.state.write_text(json.dumps({"room": "", "recents": [RECENT], "hosts": [fake.ip("Attic")]}))
        s = ps.Sonos({"sonos_ask_first": [], **(cfg or {})}, log=lambda *a: None, http=fake, discover=lambda: [], state_path=self.state)
        s.sleep = lambda t: None
        s.later = lambda secs, fn: None
        s.play_entry = lambda entry, z: self.played.append((entry["title"], s.current(z)["name"]))
        s.favorites = lambda: []
        self.played = []
        tools = puffs_tools.Tools.__new__(puffs_tools.Tools)
        tools.sonos = s
        tools.log_activity = lambda *a: None
        return s, tools


class Tv(Fake):
    """A cinema amplifier whose source is the TV; ht is what it says comes in (21: nothing)."""

    def __init__(self, ht="33554434", **k):
        super().__init__(**k)
        self.ht = ht

    def __call__(self, method, url, body=None, headers=None, timeout=2.0):
        n = self.by_ip(re.match(r"http://([\d.]+)", url).group(1))
        action = headers["SOAPACTION"].strip('"').split("#")[1]
        said = {"GetMediaInfo": f"<CurrentURI>x-sonos-htastream:{self.uuid(n)}:spdif</CurrentURI>",
                "GetZoneInfo": f"<HTAudioIn>{self.ht}</HTAudioIn>"}.get(action)
        if n != "Cinema" or not said:
            return super().__call__(method, url, body, headers, timeout)
        if action == "GetZoneInfo" and self.ht is None:
            raise OSError("timed out")
        return 200, f"<r><u:{action}Response>{said}</u:{action}Response></r>".replace("u:", "").encode(), {}


CHANGES = ("SetAVTransportURI", "BecomeCoordinatorOfStandaloneGroup", "Play", "Stop", "Pause")


class Started(Base):
    """27 Dec, 5 PM: Sonos said yes and the cinema stayed silent."""

    def test_rooms_already_grouped_so_are_left_as_they_are(self):
        for lead, rooms, head in (({}, ["cinema"], "Cinema"), ({"Den": "Attic"}, ["den", "attic"], "Attic")):
            f = Fake(lead={**{n: n for n in ROOMS}, **lead})
            s, t = self.make(f)
            self.assertEqual(t.music_find_room({"rooms": rooms})[0], head)
            self.assertEqual([c for c in f.calls if c[1] in CHANGES], [])

    def test_a_tv_that_is_on_keeps_its_speaker(self):
        for ht in ("33554434", None):   # a signal, or no answer about it
            for heard in ("", "play moonlit otters", "don't play in the cinema"):   # not heard, or not that room
                f = Tv(ht)
                s, t = self.make(f)
                t.music_heard = heard
                with self.assertRaisesRegex(puffs_tools.ToolError, "the TV is on in Cinema, so the music didn't start"):
                    t.music_find_room({"room": "cinema"})
                self.assertFalse(t.music_take)
                with self.assertRaisesRegex(puffs_tools.ToolError, "TV is on"):
                    t.t_music("play_recent", query="moonlit otters", room="cinema")
                self.assertEqual(([c for c in f.calls if c[1] in CHANGES], self.played), ([], []))
            with self.assertRaisesRegex(ps.SonosError, "TV is on"):
                s.play_recent(query="moonlit otters", room="cinema")

    def test_other_music_takes_a_named_room_from_its_tv(self):   # 27 Dec
        for heard in (None, "play moonlit otters in the cinema"):   # None: no call, so the room asked for is all there is
            f = Tv()
            s, t = self.make(f)
            t.music_heard = heard
            self.assertEqual(t.music_find_room({"room": "cinema"})[0], "Cinema")
            self.assertTrue(t.music_take)
            t.t_music("play_recent", query="moonlit otters", room="cinema")
            self.assertEqual(self.played, [("Moonlit Otters", "Cinema")])
            self.assertEqual(f.changed_volume(), [])
            for action in ("play", "resume"):   # nothing new to play there: the TV stays
                with self.assertRaisesRegex(puffs_tools.ToolError, "TV is on"):
                    t.t_music(action, rooms=["cinema"])

    def test_everywhere_never_takes_a_tv(self):
        for args, heard in (({"group_name": "everywhere"}, "everywhere, not too loud in the cinema"), ({"except_rooms": ["cinema"]}, "everywhere but the cinema")):
            f = Tv()
            s, t = self.make(f)
            t.music_heard = heard
            t.t_music("play_recent", query="moonlit otters", **args)
            self.assertEqual([c for c in f.calls if c[0] == "Cinema" and c[1] in CHANGES], [])

    def test_a_tv_room_leads_only_when_no_other_can(self):
        for lead in ({}, {"Den": "Cinema"}):
            f = Tv(lead={**{n: n for n in ROOMS}, **lead})
            s, t = self.make(f)
            self.assertEqual(t.music_find_room({"rooms": ["cinema", "den"]})[0], "Den")
            self.assertEqual(f.groups()["Den"], ["Cinema", "Den"])

    def test_a_late_room_is_asked_again_until_it_was_in(self):
        f = Tv()
        s, t = self.make(f)
        laters, s.forming = [], 1
        s.later = lambda secs, fn: laters.append(fn)
        z = lambda n: next(m for m in s.topology(fresh=True) if m["name"] == n)  # noqa: E731
        two = {z("Den")["uuid"], z("Cinema")["uuid"]}
        s.join_later([z("Cinema")], z("Den"), two)
        laters.pop()()
        self.assertEqual(f.groups()["Cinema"], ["Cinema"])      # not named: its TV keeps it
        laters.clear()
        s.join_later([z("Cinema")], z("Den"), two, take=["Cinema"])
        laters.pop()()
        self.assertEqual(f.groups()["Den"], ["Cinema", "Den"])
        f.lead["Cinema"] = "Cinema"                             # the TV is put on again
        while laters:
            laters.pop()()
        self.assertEqual(f.groups()["Cinema"], ["Cinema"])

    def test_a_tv_that_is_off_does_not_stand_in_the_way(self):
        for ht in ("0", "21"):
            s, t = self.make(Tv(ht))
            self.assertEqual(t.music_find_room({"room": "cinema"})[0], "Cinema")

    def test_the_other_rooms_play_and_the_tv_is_said(self):
        f = Tv()
        s, t = self.make(f)
        said = t.t_music("play_recent", query="moonlit otters", group_name="everywhere", except_rooms=["pantry", "bunk room"])
        self.assertEqual(f.groups()["Attic"], ["Attic", "Den"])
        self.assertEqual([c for c in f.calls if c[0] == "Cinema" and c[1] in CHANGES], [])
        self.assertIn("The TV is on in Cinema, so it was left alone.", said)

    def test_only_the_leader_is_waited_for(self):   # 30 Dec: one of five missed an answer, and nothing was started
        class Slow(Fake):
            slow = 3   # the den's own view is old for this many looks

            def __call__(self, method, url, body=None, headers=None, timeout=2.0):
                if self.ip("Den") in url and headers["SOAPACTION"].strip('"').endswith("GetZoneGroupState") and self.slow:
                    self.slow -= 1
                    lead, self.lead = self.lead, {n: n for n in self.names}
                    try:
                        return super().__call__(method, url, body, headers, timeout)
                    finally:
                        self.lead = lead
                return super().__call__(method, url, body, headers, timeout)
        f = Slow()
        s, t = self.make(f)
        self.assertEqual(t.music_find_room({"rooms": ["attic", "den"]})[0], "Attic")
        f = Slow()
        f.slow = 10 ** 6
        s, t = self.make(f)
        self.assertEqual(t.music_find_room({"rooms": ["attic", "den"]})[0], "Attic")
        self.assertEqual(f.groups()["Attic"], ["Attic", "Den"])

    def late(self, **k):
        f = Fake(off={"Den"}, **k)
        s, t = self.make(f)
        todo = []
        s.later = lambda secs, fn: todo.append((secs, fn))
        self.assertEqual(t.music_find_room({"rooms": ["attic", "den", "pantry"]})[0], "Attic")
        self.assertEqual((f.groups()["Attic"], len(todo)), (["Attic", "Pantry"], 1))
        return f, s, t, todo

    def test_a_room_that_is_late_joins_while_it_plays(self):
        f, s, t, todo = self.late()
        f.off = set()
        todo.pop()[1]()
        self.assertEqual(f.groups()["Attic"], ["Attic", "Den", "Pantry"])
        todo.pop()[1]()                       # looked at once more, and that's all
        self.assertEqual((todo, f.changed_volume()), ([], []))

    def test_it_is_asked_only_a_few_times_and_not_after_a_pause(self):
        f, s, t, todo = self.late()
        for _ in range(9):
            if todo:
                todo.pop()[1]()
        self.assertEqual(todo, [])
        f, s, t, todo = self.late()
        t.t_music("pause", room="attic")
        f.off = set()
        todo.pop()[1]()
        self.assertEqual((f.groups()["Attic"], todo), (["Attic", "Pantry"], []))

    def test_a_silent_leader_gives_way_to_the_next(self):
        f = Fake()
        s, t = self.make(f)
        s.topology()
        f.off = {"Attic"}
        self.assertEqual(t.music_find_room({"rooms": ["attic", "den", "pantry"]})[0], "Den")
        f = Fake()
        s, t = self.make(f)
        s.topology()
        f.off = {"Attic", "Den"}
        with self.assertRaisesRegex(puffs_tools.ToolError, "^Not played: the speakers didn't finish regrouping"):
            t.music_find_room({"rooms": ["attic", "den"]})


class Rooms(Base):
    def test_several_rooms_become_one_group_then_play(self):
        f = Fake()
        s, t = self.make(f)
        said = t.t_music("play_recent", query="moonlit otters", rooms=["the attic", "den"])
        self.assertEqual(f.groups()["Attic"], ["Attic", "Den"])
        self.assertEqual(self.played, [("Moonlit Otters", "Attic")])
        self.assertIn("Attic and Den", said)
        joins = [i for i, c in enumerate(f.calls) if c[1] == "SetAVTransportURI"]
        self.assertTrue(joins)   # grouped before it plays (play_entry is after the calls)
        self.assertEqual(f.changed_volume(), [])

    def test_everything_but_one_room(self):
        f = Fake()
        s, t = self.make(f)
        said = t.t_music("play_recent", query="moonlit otters", except_rooms=["cinema"])
        self.assertEqual(f.groups()["Attic"], ["Attic", "Bunk Room", "Den", "Pantry"])
        self.assertEqual(f.lead["Cinema"], "Cinema")
        self.assertIn("everywhere but Cinema", said)

    def test_define_a_group_by_voice_then_use_it_later(self):
        f = Fake()
        s, t = self.make(f)
        out = t.t_music("define_group", group_name="upstairs", except_rooms=["the cinema"])
        self.assertIn("every room but Cinema", out)
        kept = json.loads(self.state.read_text())["groups"]
        self.assertEqual(kept, {"upstairs": {"name": "upstairs", "except": ["Cinema"]}})
        s2, t2 = self.make(f)   # a new bridge start: read back from music.json
        self.state.write_text(json.dumps({"recents": [RECENT], "groups": kept, "hosts": [f.ip("Attic")]}))
        s2._load()
        said = t2.t_music("play_recent", query="moonlit otters", group_name="Upstairs")
        self.assertTrue(said.startswith("Moonlit Otters, playing upstairs."), said)
        self.assertNotIn("Cinema", f.groups()["Attic"])
        said = t2.t_music("pause", room="upstairs")   # said as a room: the group, by its name
        self.assertTrue(said.startswith("Paused upstairs."), said)

    def test_a_new_speaker_follows_an_all_but_group(self):
        f = Fake()
        s, t = self.make(f)
        t.t_music("define_group", group_name="upstairs", except_rooms=["cinema"])
        f.names.append("Eaves")
        f.lead["Eaves"] = "Eaves"
        f.vol["Eaves"] = 20
        s.zones_at = 0
        t.t_music("play_recent", query="moonlit otters", group_name="upstairs")
        self.assertIn("Eaves", f.groups()["Attic"])

    def test_offline_speakers_are_skipped_and_said(self):
        f = Fake(off={"Den"})
        s, t = self.make(f)
        t.t_music("define_group", group_name="loft", rooms=["attic", "den", "bunk room"])
        said = t.t_music("play_recent", query="moonlit otters", group_name="loft")
        self.assertIn("Den hasn't joined yet, and is asked again.", said)
        self.assertEqual(f.groups()["Attic"], ["Attic", "Bunk Room"])
        # a speaker gone from the list altogether
        f.off = set()
        f.names.remove("Pantry")
        del f.lead["Pantry"]
        t.t_music("define_group", group_name="kitchenish", rooms=["attic", "den"])
        s.state["groups"]["kitchenish"]["rooms"].append("Pantry")
        said = t.t_music("pause", group_name="kitchenish")
        self.assertIn("Pantry didn't answer", said)

    def test_a_bigger_group_only_loses_rooms_from_our_group(self):
        everyone = {n: "Cinema" for n in ROOMS}   # all five together, the cinema leading
        f = Fake(lead=everyone, playing={"Cinema"})
        s, t = self.make(f)
        said = t.t_music("play_recent", query="moonlit otters", except_rooms=["cinema"])
        grp = next(g for c, g in f.groups().items() if "Attic" in g)
        self.assertEqual(grp, ["Attic", "Bunk Room", "Den", "Pantry"])
        self.assertEqual(f.lead["Cinema"], "Cinema")
        self.assertIn("Cinema left the group.", said)
        self.assertEqual(f.changed_volume(), [])
        self.assertFalse([c for c in f.calls if c[1] in ("Pause", "Stop")])

    def test_one_room_out_of_a_big_group_plays_alone(self):
        """The 27 Dec find: one portable speaker named, its whole group of five played."""
        f = Fake(lead={n: "Attic" for n in ROOMS}, playing={"Attic"})
        s, t = self.make(f)
        said = t.t_music("play_recent", query="moonlit otters", room="pantry")
        self.assertEqual(f.lead["Pantry"], "Pantry")
        self.assertEqual(sorted(f.groups()["Attic"]), ["Attic", "Bunk Room", "Cinema", "Den"])
        self.assertEqual(self.played, [("Moonlit Otters", "Pantry")])
        self.assertIn("Pantry", said)

    def test_a_room_playing_apart_is_left_alone(self):
        f = Fake(lead={"Attic": "Attic", "Bunk Room": "Attic", "Cinema": "Cinema", "Den": "Den", "Pantry": "Den"},
                 playing={"Cinema", "Den"})
        s, t = self.make(f)
        t.t_music("play_recent", query="moonlit otters", rooms=["attic", "bunk room", "den"])
        self.assertEqual(f.touched("Cinema"), [])
        self.assertEqual(f.lead["Pantry"], "Pantry")   # Den left its group; Pantry plays on by itself
        self.assertEqual(f.touched("Pantry"), [])
        self.assertEqual(f.lead["Den"], f.lead["Attic"])

    def test_volume_for_several_rooms_keeps_each_rooms_limit(self):
        f = Fake()
        s, t = self.make(f, cfg={"sonos_volume_max_rooms": {"Cinema": 60}})
        t.t_music("set_volume", volume=55, rooms=["attic", "cinema"])
        self.assertEqual((f.vol["Attic"], f.vol["Cinema"]), (45, 55))
        self.assertEqual(f.lead, {n: n for n in ROOMS})   # no grouping for a volume

    def test_a_number_said_for_rooms_is_exactly_that(self):
        f = Fake()
        s, t = self.make(f)
        f.vol.update({"Attic": 40, "Den": 5, "Pantry": 0})
        t.t_music("set_volume", volume=20, rooms=["attic", "den", "pantry"])
        self.assertEqual([f.vol[r] for r in ("Attic", "Den", "Pantry")], [20, 20, 20])
        f.vol.update({"Attic": 40, "Den": 5, "Pantry": 0})
        t.t_music("volume_down", rooms=["attic", "den", "pantry"])
        self.assertEqual([f.vol[r] for r in ("Attic", "Den", "Pantry")], [24, 3, 0])    # quieter: each its share

    def test_louder_never_turns_a_loud_one_down_and_goes_from_where_it_is(self):   # as Puffs (test_rooms_no_mac)
        f = Fake()
        s, t = self.make(f)
        f.vol.update({"Attic": 53, "Den": 53})
        t.t_music("volume_up", rooms=["attic", "den"])
        self.assertEqual((f.vol["Attic"], f.vol["Den"]), (53, 53))
        f.vol["Attic"] = 10
        s.vol_rooms([s.zone("Attic")], 35, drag=12, came=30)      # shown at 30 still
        self.assertEqual(f.vol["Attic"], 15)
        s.vol_rooms([s.zone("Attic")], 30, drag=12, came=30)
        self.assertEqual(f.vol["Attic"], 10)

    def test_one_room_as_before(self):
        f = Fake()
        s, t = self.make(f)
        t.t_music("pause", room="den")
        self.assertEqual([c[1] for c in f.touched("Den") if c[1] == "Pause"], ["Pause"])
        self.assertEqual(f.lead, {n: n for n in ROOMS})
        self.assertIsNone(t.music_rooms(room="den"))

    def test_unknown_group_and_room_are_said(self):
        f = Fake()
        s, t = self.make(f)
        with self.assertRaises(puffs_tools.ToolError) as e:
            t.t_music("play_recent", query="moonlit otters", group_name="garage")
        self.assertIn("no group called garage", str(e.exception))
        with self.assertRaises(puffs_tools.ToolError) as e:
            t.t_music("define_group", group_name="x", rooms=["ballroom"])
        self.assertIn("The rooms are Attic", str(e.exception))
        self.assertEqual(f.lead, {n: n for n in ROOMS})

    def test_closest_name_is_offered(self):
        f = Fake()
        s, t = self.make(f)
        with self.assertRaises(puffs_tools.ToolError) as e:
            t.t_music("play_recent", query="moonlite oter", room="den")
        self.assertIn('The closest is "Moonlit Otters"', str(e.exception))
        self.assertIn("one short question", str(e.exception))
        self.assertNotIn("in your recent music", str(e.exception))
        self.assertEqual(s.closest("zebra polka"), "")
        self.assertEqual(f.lead, {n: n for n in ROOMS})   # nothing regrouped for a name not found

    def test_the_description_never_says_it_cant_group(self):
        d = next(x for x in puffs_tools.TOOL_DEFS if x["name"] == "music")
        self.assertIn("define_group", d["input_schema"]["properties"]["action"]["enum"])
        for k in ("rooms", "except_rooms", "group_name"):
            self.assertIn(k, d["input_schema"]["properties"])
        self.assertIn("Never say you can't group", d["description"])
        self.assertIn("Never say you can't group", mem.CallTools.ANY_MUSIC)


class AfterTheCall(Base):
    """In a call, "find" goes to the keychain: the group is formed on the Mac first and the keychain gets its leader."""

    def call(self, t, reply):
        f = mem.Finder()
        f.on = True
        told = []

        def tell(**k):
            told.append(k)
            f.answer(json.dumps({"id": k["find"]["id"], "text": reply(k["find"]["room"])}).encode())
        return mem.CallTools(t, mem.About({}, ""), {}, tell, finder=f), told

    def test_find_starts_on_the_formed_group(self):
        f = Fake(lead={n: "Cinema" for n in ROOMS}, playing={"Cinema"})
        s, t = self.make(f)
        t.t_music("define_group", group_name="upstairs", except_rooms=["cinema"])
        later = lambda room: (f"Not playing yet. Puffs looks for it and starts it in {room} by itself as soon as this "
                              "call ends.")
        ct, told = self.call(t, later)
        out, bad = ct.run("music", {"action": "play_recent", "query": "Otter Band", "room": "", "group_name": "upstairs"})
        self.assertFalse(bad)
        lead = told[0]["find"]["room"]
        self.assertEqual(sorted(n for n in ROOMS if f.lead[n] == lead), ["Attic", "Bunk Room", "Den", "Pantry"])
        self.assertIn("starts it upstairs by itself", out)
        self.assertEqual(out.count("call ends"), 1)
        self.assertIn("Cinema left the group.", out)
        self.assertEqual(f.changed_volume(), [])

    def test_one_room_named_in_a_call_is_taken_out_of_its_group(self):
        f = Fake(lead={n: "Attic" for n in ROOMS}, playing={"Attic"})
        s, t = self.make(f)
        ct, told = self.call(t, lambda room: f"Playing now in {room}.")
        out, _ = ct.run("music", {"action": "play_recent", "query": "Otter Band", "room": "pantry"})
        self.assertEqual(told[0]["find"]["room"], "Pantry")
        self.assertEqual(f.lead["Pantry"], "Pantry")

    def test_no_room_is_as_before(self):
        f = Fake(lead={n: "Attic" for n in ROOMS})
        s, t = self.make(f)
        ct, told = self.call(t, lambda room: "Playing now.")
        ct.run("music", {"action": "play_recent", "query": "Otter Band", "room": ""})
        self.assertEqual(told[0]["find"]["room"], "")
        self.assertEqual(f.lead, {n: "Attic" for n in ROOMS})

    def test_not_found_offers_the_closest(self):
        f = Fake()
        s, t = self.make(f)
        ct, _ = self.call(t, lambda room: "Not played: Sonos couldn't find or start that. Nothing changed.")
        out, _ = ct.run("music", {"action": "play_recent", "query": "moonlite oter", "room": ""})
        self.assertIn('closest in their recent music is "Moonlit Otters"', out)

    def test_a_room_that_isnt_there_asks_nothing_of_the_keychain(self):
        f = Fake()
        s, t = self.make(f)
        ct, told = self.call(t, lambda room: "never")
        out, bad = ct.run("music", {"action": "play_recent", "query": "Otter Band", "rooms": ["ballroom"]})
        self.assertTrue(bad)
        self.assertEqual(told, [])


if __name__ == "__main__":
    unittest.main()
