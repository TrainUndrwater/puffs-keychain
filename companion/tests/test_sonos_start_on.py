"""31 Dec: some speakers play only when music starts on them first and the others are added after. The room music starts on by itself
(Puffs' own setting, handed over: POST /music/first), on the Mac's own ways to start music; the keychain's: tests/host/test_start_on.py and
test_first_room.py. Made-up rooms and speakers: nothing plays, no network. Here it is the Pantry."""
import contextlib
import io
import json
import re
import sys
import types
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_sonos_ask_first as first  # noqa: E402
from test_sonos_ask_first import UP, House  # noqa: E402
import puffs_away  # noqa: E402
import puffs_live as live  # noqa: E402
import puffs_live_memory as mem  # noqa: E402
import puffs_sonos as sonos  # noqa: E402

FIRST = "Pantry"
OTHERS = [r for r in UP if r != FIRST]
JOIN = "SetAVTransportURI"


class Alone(House):
    """silent: told to play, these stay still. heard: each start, the leader and who was with it then."""

    def __init__(self, *a, **k):
        super().__init__(*a, **k)
        self.silent, self.pos, self.log = set(), 0, []

    def starts(self, n):
        self.log.append((n, sorted(m for m in self.names if self.lead[m] == n)))
        if n not in self.silent:
            self.playing.add(n)

    def __call__(self, method, url, body=None, headers=None, timeout=2.0):
        n, a = self.by_ip(re.match(r"http://([\d.]+)", url).group(1)), headers["SOAPACTION"].strip('"').split("#")[1]
        was = set(self.playing)
        got = super().__call__(method, url, body, headers, timeout)
        if a == "Play" and self.lead[n] == n:
            self.playing = was
            self.starts(n)
        if a == "GetPositionInfo":
            self.pos += 1
            return 200, f"<x><RelTime>0:00:{self.pos % 60:02}</RelTime></x>".encode(), {}
        return got


class StartOn(first.rooms.Base):
    go, play = first.First.go, first.First.play

    def here(self, lead=None, plays=None, on=FIRST, **cfg):
        f = Alone(lead, playing=[plays] if plays else [])
        s, t = self.go(f)
        s.cfg.update(cfg)
        if on is not None:
            self.assertTrue(s.first_take(json.dumps({"room": on}).encode()))
        s.play_entry = lambda entry, z: (self.played.append(z["name"]), f.starts(z["name"]))
        self.timers = []
        s.later = lambda secs, fn: self.timers.append(fn)
        return f, s, t

    def run_timers(self, most=3):
        for _ in range(most):
            if self.timers:
                self.timers.pop(0)()

    def good(self, f, rooms=UP):
        self.assertEqual({f.lead[r] for r in rooms}, {FIRST}, f.lead)
        self.assertEqual(f.log[0], (FIRST, [FIRST]))        # it began with nobody else
        self.assertEqual(f.changed_volume(), [])
        self.assertEqual(f.lead["Cinema"], "Cinema")

    LEADS = (None, {**{r: r for r in first.ROOMS}, **{r: FIRST for r in OTHERS}}, {**{r: r for r in first.ROOMS}, **{r: "Attic" for r in UP}})

    def test_new_music(self):
        for lead in self.LEADS:
            for plays in (None, "Attic" if not lead or lead["Attic"] == "Attic" else FIRST):
                with self.subTest((lead, plays)):
                    f, s, t = self.here(lead, plays)
                    self.play(t, group_name="upstairs")
                    self.good(f)
                    self.assertEqual(self.played, [FIRST])
                    joined = [i for i, c in enumerate(f.calls) if c[1] == JOIN and c[0] in OTHERS]
                    self.assertTrue(joined)
                    self.assertGreater(joined[0], max(i for i, c in enumerate(f.calls[:joined[0] + 1]) if c[1] == "GetPositionInfo"))

    def test_play_on_what_is_loaded(self):
        for say in ("play", "resume"):
            for lead in self.LEADS[1:]:
                with self.subTest((say, lead)):
                    f, s, t = self.here(lead)
                    t.t_music(say, group_name="upstairs")
                    self.good(f)
                    f, s, t = self.here(lead)
                    s.select("Attic")
                    s.act("play")                    # the button: it doesn't wait for the others
                    self.run_timers()
                    self.good(f)

    def test_what_plays_goes_on_as_it_is(self):
        for lead, plays in ((self.LEADS[1], FIRST), (self.LEADS[2], "Attic"), (None, "Attic")):
            f, s, t = self.here(lead, plays)
            t.t_music("play", group_name="upstairs")
            self.assertEqual({f.lead[r] for r in UP}, {plays})
            self.assertEqual(f.did("BecomeCoordinatorOfStandaloneGroup", "Pause", "DelegateGroupCoordinationTo"), [])

    def test_a_tapped_recent(self):
        for lead in self.LEADS[1:]:
            f, s, t = self.here(lead)
            s.select("Attic")
            s.play_recent("r1")
            self.run_timers()
            self.good(f)

    def test_it_stays_silent(self):
        f, s, t = self.here(self.LEADS[1])
        f.silent = {FIRST}
        said = self.play(t, group_name="upstairs")
        self.assertIn("It didn't start in the Pantry, so the others play without it for now.", said)
        lead = f.lead["Attic"]
        self.assertIn(lead, OTHERS)
        self.assertEqual(({f.lead[r] for r in OTHERS}, self.played), ({lead}, [FIRST, lead]))
        self.run_timers()
        self.assertEqual(f.lead[FIRST], lead)        # told to join them
        self.assertNotIn(FIRST, f.playing)

    def test_what_was_loaded_stays_silent_there(self):
        f, s, t = self.here(self.LEADS[1])
        f.silent = {FIRST}
        t.t_music("resume", group_name="upstairs")
        lead = f.lead[FIRST]
        self.assertIn(lead, OTHERS)
        self.assertEqual(({f.lead[r] for r in UP}, f.playing), ({lead}, {lead}))

    def test_it_does_not_answer(self):
        f, s, t = self.here()
        f.off = {FIRST}
        self.play(t, group_name="upstairs")
        self.assertEqual(({f.lead[r] for r in OTHERS}, len(self.played)), ({f.lead["Attic"]}, 1))

    def test_not_asked_for_or_not_set(self):
        for on in ("", None, "Cinema", "Sunroom"):
            f, s, t = self.here(self.LEADS[1], on=on)
            self.play(t, group_name="upstairs")
            self.assertEqual(f.did("BecomeCoordinatorOfStandaloneGroup"), [], on)
            self.assertEqual({f.lead[r] for r in UP}, {FIRST})
        f, s, t = self.here(self.LEADS[1])
        self.play(t, room="Pantry")                  # alone: nothing to wait for
        self.assertEqual(self.played, [FIRST])

    def test_what_the_keychain_orders_has_it_lead(self):
        for lead in self.LEADS:
            f, s, t = self.here(lead)
            t.music_find_room({"rooms": UP})
            self.assertEqual({f.lead[r] for r in UP}, {FIRST}, lead)



class FromPuffs(StartOn):
    """What the bridge keeps of it. (The ways to start, above, run in StartOn alone.)"""
    for _n in [n for n in dir(StartOn) if n.startswith("test_")]:
        locals()[_n] = None

    def lines(self, s):
        return [x for x in self.logs if "first room" in x]

    def again(self, s, **cfg):
        return sonos.Sonos({**s.cfg, **cfg}, log=self.logs.append, state_path=s.state_path)

    def test_known_none_and_not_known_over_a_restart(self):
        f, s, t = self.here(on=None)
        self.assertIsNone(self.again(s).first_room)
        self.assertFalse(s.first_path.exists())
        for on in ("Pantry", "", "Caf\u00e9"):
            self.assertTrue(s.first_take(json.dumps({"room": on}).encode()))
            self.assertEqual((self.again(s).first_room, s.first_path.stat().st_mode & 0o777), (on, 0o600))
        self.assertEqual([x.name for x in s.first_path.parent.glob("*first*")], [s.first_path.name])
        for bad in (b"", b"[]", b"{}", b'{"room": null}', b'{"room": ["Den"]}', b'{"room": "A|B"}', b'{"room": "A\\nB"}', json.dumps({"room": "x" * 47}).encode()):
            self.assertFalse(s.first_take(bad), bad)
            self.assertEqual(self.again(s).first_room, "Caf\u00e9")
        s.first_path.write_text("{")
        self.assertIsNone(self.again(s).first_room)
        self.assertNotRegex(" ".join(self.logs), "Pantry|Caf")

    def test_not_known_starts_as_without_it_and_says_so_once(self):
        f, s, t = self.here(self.LEADS[1], on=None, sonos_start_on=FIRST)     # the config's old key counts for nothing
        for _ in range(3):
            self.play(t, group_name="upstairs")
        self.assertEqual(f.did("BecomeCoordinatorOfStandaloneGroup"), [])
        self.assertEqual(self.lines(s), ["music: first room: not known yet, Puffs hasn't said: started as without it"])

    def test_one_that_is_gone_is_said_once(self):
        f, s, t = self.here(self.LEADS[1], on="Sunroom")
        for _ in range(3):
            self.play(t, group_name="upstairs")
        self.assertEqual(self.lines(s)[1:], ["music: first room: not among the rooms now: started as without it"])
        self.assertNotIn("Sunroom", " ".join(self.logs))

    def test_a_start_after_the_bridge_restarted(self):
        f, s, t = self.here(self.LEADS[1])
        s._first_load()
        self.play(t, group_name="upstairs")
        self.good(f)

    def test_not_kept_is_asked_for_again(self):
        f, s, t = self.here(on=None)
        there, s.first_path = s.first_path, Path("/dev/null/x.json")
        self.assertFalse(s.first_take(b'{"room": "Pantry"}'))
        s.first_path = there
        self.assertTrue(s.first_take(b'{"room": "Pantry"}'))
        self.assertEqual(self.again(s).first_room, "Pantry")

    def test_the_name_as_puffs_can_draw_it(self):
        f, s, t = self.here(on="Kid's Room")
        self.assertTrue(all(map(s.is_first, ("Kid's Room", "kid\u2019s room", "Kid's Room \U0001f9f8"))))
        self.assertFalse(any(map(s.is_first, ("Kid's Room 2", "", "\U0001f9f8"))))


class InACall(unittest.TestCase):
    """The Mac on: the call's tool only hands the wish to Puffs, which checks, keeps and answers."""

    def tools(self, first, answer="Set."):
        self.told, f = [], mem.Finder()
        f.first = first

        def tell(**k):
            self.told.append(k)
            if answer:
                f.answer(json.dumps({"id": k["first"]["id"], "text": answer}).encode())
        have = types.SimpleNamespace(run=lambda n, a: self.fail(n), music_card=None, ACTION_TOOLS=(), definitions=lambda: [])
        f.FIRST_S = .05
        return mem.CallTools(have, mem.About({}, ""), {}, tell, finder=f)

    def test_handed_over(self):
        t = self.tools(True)
        self.assertIn("first_room", [d["name"] for d in t.definitions()])
        self.assertEqual(t.run("first_room", {"action": "set", "room": "the den"}), ("Set.", False))
        self.assertEqual({k: v for k, v in self.told[0]["first"].items() if k != "id"}, {"do": "set", "room": "the den"})
        self.assertTrue(t.run("first_room", {"action": "play", "room": "den"})[1])
        self.assertEqual(len(self.told), 1)
        self.assertIn("may or may not have changed", self.tools(True, "").run("first_room", {"action": "none", "room": ""})[0])
        for names in (live.OPEN_TOOLS, live.NOTE_TOOLS):
            self.assertIn("first_room", names)

    def test_an_older_puffs_is_not_offered_it(self):
        t = self.tools(False)
        self.assertNotIn("first_room", [d["name"] for d in t.definitions()])
        self.assertTrue(t.run("first_room", {"action": "none", "room": ""})[1])
        self.assertEqual(self.told, [])


class Reminders(unittest.TestCase):
    """The same hand-over for a reminder (firmware remind.c): Puffs keeps it, nothing of it stays or is logged on the Mac."""

    def tools(self, on, answer="Set."):
        self.told, f = [], mem.Finder()
        f.remind, f.FIRST_S = on, .05

        def tell(**k):
            self.told.append(k)
            if answer:
                f.answer(json.dumps({"id": k["remind"]["id"], "text": answer}).encode())
        have = types.SimpleNamespace(run=lambda n, a: self.fail(n), music_card=None, ACTION_TOOLS=(), definitions=lambda: [],
                                     log_activity=lambda *a: self.fail("logged"))
        return mem.CallTools(have, mem.About({}, ""), {}, tell, finder=f)

    def test_handed_over(self):
        t, ask = self.tools(True), {"action": "set", "when": "at 5", "text": "say \"hi\" " + "é" * 100}
        self.assertIn("reminder", [d["name"] for d in t.definitions()])
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
            self.assertEqual(t.run("reminder", ask), ("Set.", False))
        self.assertEqual(out.getvalue(), "")
        got = self.told[0]["remind"]
        self.assertEqual((got["do"], got["when"]), ("set", "at 5"))
        self.assertLessEqual(len(got["text"].encode()), 160)
        self.assertTrue(t.run("reminder", {"action": "repeat", "when": "", "text": ""})[1])
        self.assertEqual(len(self.told), 1)
        self.assertIn("may or may not be set", self.tools(True, "").run("reminder", ask)[0])
        self.assertIn("reminder", live.NOTE_TOOLS)
        self.assertNotIn("reminder", live.OPEN_TOOLS)    # its list says what they asked for before

    def test_an_older_puffs_is_not_offered_it(self):
        t = self.tools(False)
        self.assertNotIn("reminder", [d["name"] for d in t.definitions()])
        self.assertTrue(t.run("reminder", {"action": "list", "when": "", "text": ""})[1])
        self.assertEqual(self.told, [])


class Route(unittest.TestCase):
    def test_in_the_body_and_never_logged(self):
        b = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()
        h = b[b.index('if self.path == "/music/first"'):][:620]
        self.assertLess(h.index("self._authorized()"), h.index("first_take("))
        self.assertNotIn("log(", h[:h.index("MUSIC_POST")])
        self.assertNotIn('"start_on"', b)
        self.assertTrue(puffs_away.away_allowed("POST", "/music/first"))     # as /music/limits
        self.assertFalse(puffs_away.away_allowed("GET", "/music/first"))


if __name__ == "__main__":
    unittest.main()
