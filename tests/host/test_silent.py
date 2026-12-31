"""The silent test of music requests (firmware/main/sonos_test.c, companion/puffs_sonos_test.py) against a made-up home: nobody may
hear it, and whatever happens in the middle, every speaker ends as it was. Nothing goes to any real speaker."""
import copy
import ctypes
import json
import os
import pathlib
import random
import subprocess
import sys
import tempfile
import time
import unittest

import silent_world as S
import start_world as W

FW = W.pathlib.Path(__file__).resolve().parents[2] / "firmware/main"
CINEMA = dict(names="Cinema", rooms="cinema", said="play it in the cinema")
SAME = ("lead", "mute", "vol", "lists", "alarms")
QUEUE = ("items", "songs", "uri", "meta", "mode", "track", "pos")


class Silent(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tz = os.environ.get("TZ")
        os.environ["TZ"] = "UTC"
        time.tzset()
        cls.tmp = tempfile.TemporaryDirectory()
        cls.sos = [W.build(FW, pathlib.Path(cls.tmp.name) / f"b{i}", silent=True) for i in range(3)]   # (a restart needs memory of its own)

    @classmethod
    def tearDownClass(cls):
        os.environ.pop("TZ")
        if cls.tz:
            os.environ["TZ"] = cls.tz
        time.tzset()
        cls.tmp.cleanup()

    def setUp(self):
        self.was = os.getcwd()
        self.dir = tempfile.TemporaryDirectory()
        os.chdir(self.dir.name)
        os.mkdir("puffs")

    def tearDown(self):
        os.chdir(self.was)
        self.dir.cleanup()

    def fresh(self):
        for f in ("mac.txt", "mac.jsonl", "sonostest.log", "puffs/sonostest.txt", "puffs/sonostest.txt.new", "puffs/sonostest.left", "puffs/sonostest.known", "mac.left"):
            pathlib.Path(f).unlink(missing_ok=True)

    def home(self, change=None, **k):
        self.fresh()
        h = S.Home(**k)
        if change:
            change(h)
        self.before = copy.deepcopy({"q": h.q, **{x: getattr(h, x) for x in SAME}})
        return h

    def result(self):
        lines = pathlib.Path("sonostest.log").read_text().splitlines()
        self.assertEqual(len(lines), 1)
        return json.loads(lines[0])

    def as_it_was(self, h, queues=True, why=""):
        why = (why, h.logs, h.maclog)
        self.assertEqual({r for r in S.ROOMS if h.sounds(r) and r not in h.outside}, set(), why)
        self.others_went_on(h)
        self.assertEqual({x: getattr(h, x) for x in SAME}, {x: self.before[x] for x in SAME}, why)
        for r in S.ROOMS:
            if queues and h.lead[r] == r:
                keys = QUEUE if h.q[r]["songs"] else QUEUE[:5]
                self.assertEqual({k: h.q[r][k] for k in keys}, {k: self.before["q"][r][k] for k in keys}, (r, *why))
        self.assertFalse(pathlib.Path("puffs/sonostest.txt").exists() or pathlib.Path("puffs/sonostest.txt.new").exists(), why)
        self.assertFalse(pathlib.Path("mac.txt").exists(), why)

    def others_went_on(self, h, why=""):           # what plays elsewhere: no command, and never interrupted
        self.assertEqual(h.sent_outside(), [], (why, h.logs, h.maclog))
        for r in h.outside:
            self.assertEqual({k: h.q[r].get(k) for k in (*QUEUE, "state")}, {k: self.before["q"][r].get(k) for k in (*QUEUE, "state")}, (r, why, h.logs))
            self.assertEqual([getattr(h, x)[r] for x in ("lead", "mute", "vol")], [self.before[x][r] for x in ("lead", "mute", "vol")], (r, why, h.logs))

    def never_heard(self, h, ms=0):
        self.assertLessEqual(sum(b - a for a, b, _ in h.audible), ms, (h.audible, h.logs))

    def no_names(self, h):
        for r in S.ROOMS:
            self.assertNotIn(r, h.logs + "".join(h.maclog) + pathlib.Path("sonostest.log").read_text())

    # ---- it works, and leaves no trace
    def test_upstairs_plays_unheard_and_everything_is_back(self):
        for where, lead in W.PLACES.items():
            for seed in range(3):
                with self.subTest((where, seed)):
                    h = self.home(seed=seed, lead=lead).begin(self.sos, S.Home.msg(S.Home(), probe=1))
                    self.assertEqual((h.began, h.why), (1, ""))
                    self.never_heard(h)
                    self.as_it_was(h)
                    r = self.result()
                    self.assertTrue(r["ok"], (r, h.logs))
                    self.assertEqual((r["in"], r["rooms"], r["mute_kept_on_join"], h.orders), (5, 5, 1, 1))
                    ms = r["ms"]
                    self.assertTrue(0 < ms["group"] < ms["order"] < ms["loaded"] <= ms["plays"] < ms["moves"], ms)
                    self.assertTrue(r["restored"]["groups_and_queues"] and r["restored"]["lists_gone"])
                    self.no_names(h)

    def test_the_cinema(self):
        def tv(h):
            h.q["Cinema"].update(uri="x-sonos-htastream:" + h.id("Cinema") + ":spdif", items=[], songs=0, track=0, pos=0)
        def radio(h):
            h.q["Cinema"].update(uri="x-sonosapi-stream:s1?sid=254&flags=1", meta="<DIDL><item id=\"1\"><t>A & B</t></item></DIDL>", items=[], songs=0, track=1, pos=0)
        def was_muted(h):
            h.mute["Cinema"] = 1
        def shuffled(h):
            h.q["Cinema"]["mode"] = "SHUFFLE_NOREPEAT"
        h = self.home(radio, **CINEMA)                 # the order may bring that very station: nobody could tell the two apart
        h.begin(self.sos, h.msg())
        self.assertIn("a station is loaded. Nothing was muted", h.logs)
        self.assertEqual((h.muted_ever, h.orders), (set(), 0))
        self.as_it_was(h)
        for change in (None, tv, was_muted, shuffled):
            with self.subTest(change and change.__name__):
                h = self.home(change, **CINEMA)
                h.begin(self.sos, h.msg())
                self.never_heard(h)
                self.as_it_was(h)
                self.assertTrue(self.result()["ok"], h.logs)
                self.assertEqual({r for _, r, a in h.calls if a not in S.READS | {"order"} and not r.startswith("Mac") and a != "DestroyObject"}, {"Cinema"})   # no other room is touched

    # ---- in the cinema, while others listen elsewhere
    ELSEWHERE = staticmethod(lambda h: h.listen("Loft", "Attic", "Bunk Room", "Pantry", tv="Den"))

    def test_the_cinema_while_others_listen_elsewhere(self):
        def weak(h): h.lose = lambda room, a: h.r.random() < .06
        def slow(h): h.slow_start = 29000
        def slow2(h): h.slow_start = 45000
        for change in (None, weak, slow, slow2):
            for seed in range(4):
                with self.subTest((change and change.__name__, seed)):
                    h = self.home(lambda h: (self.ELSEWHERE(h), change and change(h)), seed=seed, **CINEMA)
                    h.begin(self.sos, h.msg(only=1))
                    self.never_heard(h)
                    self.as_it_was(h)
                    self.assertEqual(h.orders > 0, True, h.logs)
                    self.assertTrue(change or self.result()["ok"], h.logs)
                    self.assertEqual({r for _, r, a in h.calls if a not in S.READS | {"order"}} - {"Cinema", "Mac/Cinema"}, set())

    def test_the_cinema_cut_off_while_others_listen_elsewhere(self):
        for at in range(2000, 40000, 3000):
            for back in (15, 118, None):
                with self.subTest((at, back)):
                    h = self.home(self.ELSEWHERE, seed=at, **CINEMA)
                    h.step, h.die_at = 0, 10 ** 9
                    try: self.cut(h, at, only=1)
                    except AssertionError: continue   # over before that
                    if back:
                        h.t_off += back * 1000
                        h.limit = h.t_off + 1500000
                    else:
                        h.alone_for(1500)
                        h.limit = h.t_off + 900000
                    h.begin(self.sos)
                    self.never_heard(h)
                    self.as_it_was(h)

    def test_only_doesnt_begin(self):
        def tv(h): h.q["Cinema"].update(uri="x-sonos-htastream:X:spdif"), h.tv.update(Cinema=33554434)
        for change, only, why in ((lambda h: None, 0, "music plays"), (lambda h: h.q["Cinema"].update(state="PLAYING"), 1, "music plays"), (tv, 1, "a TV is on"),
                                  (lambda h: h.lead.update(Cinema="Loft"), 1, "grouped with one that isn't"), (lambda h: h.lead.update(Den="Cinema"), 1, "grouped with one that isn't")):
            with self.subTest(why):
                h = self.home(lambda h: (h.listen("Loft", "Attic"), change(h)), **CINEMA)
                h.begin(self.sos, h.msg(only=only))
                self.assertIn(why, h.logs)
                self.assertEqual((h.muted_ever, h.orders), (set(), 0))
                self.assertEqual({a for _, _, a in h.calls} - S.READS - {"SaveQueue", "DestroyObject"}, set())
                self.others_went_on(h)

    def test_somebody_puts_a_room_with_the_cinema(self):   # a person: it stops, and the other room gets nothing from the test
        for at in range(6000, 30000, 2000):
            for how in (("Pantry", "Cinema"), ("Cinema", "Loft")):
                with self.subTest((at, how)):
                    h = self.home(lambda h: (h.listen("Loft", "Attic"), h.person.append((at, "regroup", *how))), seed=at, **CINEMA)
                    h.begin(self.sos, h.msg(only=1))
                    self.assertEqual(h.sent_outside(), [], h.logs)
                    self.assertEqual(h.mute, self.before["mute"], h.logs)
                    self.assertEqual(h.lead, {**self.before["lead"], how[0]: how[1]}, h.logs)
                    elsewhere = self.result()["plays_elsewhere"]     # put there in the moment before the order came in: it plays in that group, and is said
                    self.assertTrue(how[0] == "Cinema" or not elsewhere)
                    if not elsewhere: self.never_heard(h, 2500)

    def test_its_music_comes_where_a_person_has_put_the_cinema(self):   # it was asked for before: there it plays on, and the test sends that room nothing
        came = 0
        for at in range(8000, 30000, 1500):
            with self.subTest(at):
                h = self.home(lambda h: (h.listen("Loft", "Attic"), setattr(h, "slow_start", 12000), h.person.append((at, "regroup", "Cinema", "Loft"))), seed=at, **CINEMA)
                h.begin(self.sos, h.msg(only=1))
                came += h.tests(h.q["Loft"])
                self.assertEqual(h.sent_outside(), [], h.logs)
                self.assertEqual(h.mute, self.before["mute"], h.logs)
        self.assertGreater(came, 0)

    def test_ways_to_start(self):
        for more, lead in ((dict(lead="Pantry"), "Pantry"), (dict(lead="Attic", head=0), "Attic"), (dict(late=1), None), (dict(head=4000), None)):
            h = self.home()
            h.begin(self.sos, h.msg(**more))
            self.never_heard(h)
            self.as_it_was(h)
            r = self.result()
            self.assertTrue(r["ok"], h.logs)
            if lead:
                self.assertEqual(next(x for _, x, a in h.calls if a == "RemoveAllTracksFromQueue"), lead)

    # ---- when it doesn't begin
    def test_it_doesnt_begin(self):
        def full(h): h.q["Attic"]["uri"] = "x-sonos-vli:1"
        cases = {
            "music plays": lambda h: h.q["Cinema"].update(state="PLAYING"),
            "a TV is on": lambda h: (h.q["Cinema"].update(uri="x-sonos-htastream:X:spdif"), h.tv.update(Cinema=33554434)),
            "a speaker didn't answer": lambda h: setattr(h, "off", {"Cinema"}),
            "a Sonos alarm is due soon": lambda h: h.alarms.append(("14:20:00", 1)),
            "the alarms couldn't be read": lambda h: setattr(h, "alarms", None),
            "what is loaded can't be loaded again": full,
            "the Mac can't keep what is to be put back": lambda h: setattr(h, "mac_keeps", False),
        }
        for why, change in cases.items():
            with self.subTest(why):
                h = self.home(change)
                h.begin(self.sos, h.msg())
                self.assertIn(why, h.logs)
                self.assertEqual(h.muted_ever, set())
                self.assertEqual({a for _, _, a in h.calls} - S.READS - {"SaveQueue", "DestroyObject"}, set())
                self.assertEqual(h.lists, self.before["lists"])
                self.assertEqual(h.orders, 0)
        no_answer = lambda h: setattr(h, "no_tv_answer", "Den")   # noqa: E731
        h = self.home(no_answer)
        h.begin(self.sos, h.msg())
        self.assertIn("a speaker didn't answer", h.logs)
        ok = self.home(lambda h: h.alarms.extend([("14:20:00", 0), ("16:00:00", 1)]))
        ok.begin(self.sos, ok.msg())
        self.assertTrue(self.result()["ok"])

    def test_it_asks_no_speaker_at_the_wrong_time(self):
        for why, at in (("not between 9 AM and 8 PM", dict(saved_hour=8)), ("not between 9 AM and 8 PM", dict(saved_hour=20)), ("no card", dict(card=False)),
                        ("Puffs was used in the last 10 minutes", dict(touched=99000)), ("a talk is on", dict(live=True))):
            h = self.home(lambda h: h.__dict__.update(at))
            h.begin(self.sos, h.msg())
            self.assertEqual((h.began, h.why, h.calls), (0, why, []))
        h = self.home()
        h.begin(self.sos, h.msg().replace("query=quiet piano\n", ""))
        self.assertEqual((h.began, h.why), (0, "the message isn't whole"))

    def test_a_card_that_cant_be_written(self):
        h = self.home()
        os.rmdir("puffs")
        h.begin(self.sos, h.msg())
        self.assertIn("the card can't keep", h.logs)
        self.assertEqual(h.muted_ever, set())
        self.assertEqual({a for _, _, a in h.calls} - S.READS, set())
        os.mkdir("puffs")

    # ---- mutes
    def test_a_room_that_doesnt_confirm_its_mute(self):
        for r in ("Attic", "Den"):
            h = self.home(lambda h: setattr(h, "no_mute", r))
            h.begin(self.sos, h.msg())
            self.assertIn("a room didn't confirm its mute", h.logs)
            self.assertEqual(h.orders, 0)
            self.as_it_was(h)

    def test_joining_lifts_the_mute(self):
        for probe in (1, 0):
            h = self.home(lambda h: setattr(h, "lift_on_join", True))
            h.begin(self.sos, h.msg(probe=probe))
            self.assertEqual(h.orders, 0, h.logs)                # nothing was ever ordered
            self.never_heard(h)
            self.as_it_was(h)
            if probe:
                self.assertEqual(self.result()["mute_kept_on_join"], 0)
                self.assertNotIn("Den", {r for _, r, a in h.calls if a in ("SetAVTransportURI", "BecomeCoordinatorOfStandaloneGroup")})   # never with the one to ask about first

    # ---- somebody is there
    def test_a_volume_press_in_the_middle(self):
        worst = 0
        for at in range(2000, 26000, 500):
            h = self.home(lambda h: setattr(h, "person", [(at, "volume", "Loft")]), seed=at)
            h.begin(self.sos, h.msg())
            worst = max(worst, sum(b - a for a, b, _ in h.audible))
            self.never_heard(h, 1000)
            self.before["vol"]["Loft"] += 2                       # theirs, and never touched
            if not h.person:
                self.as_it_was(h, why=at)
        print(f"  heard at most {worst} ms after a volume press")

    def known(self):                                # two proven runs have told the playlist's name
        for k in range(2):
            h = self.home(seed=k) if not k else S.Home(seed=k)
            h.begin(self.sos, h.msg())
            self.assertIn(f"name is kept ({k + 1} of 2)", h.logs)
        return pathlib.Path("puffs/sonostest.known").read_text()

    def test_someone_starts_music_in_the_middle(self):
        known = self.known()
        self.starts("", 4)                          # nothing known yet: only one that comes between the order and a second after its music can be mistaken for it (how many of the 50 that are is chance)
        self.starts(known, 0)                       # from then on a person always wins

    def starts(self, known, most):
        lost = 0
        for at in range(1500, 24000, 900):
            for room in ("Attic", "Pantry"):
                with self.subTest((at, room)):
                    h = self.home(lambda h: setattr(h, "person", [(at, "music", room)]), seed=at)
                    if known:
                        pathlib.Path("puffs/sonostest.known").write_text(known)
                    h.begin(self.sos, h.msg())
                    self.never_heard(h)
                    on = [r for r, q in h.q.items() if q.get("mine") and q["state"] == "PLAYING" and h.lead[r] == r]
                    if h.lost:                              # it came right as a room was being joined, or the order went out
                        ordered = next((t for t, r, a in h.calls if a == "order"), 10 ** 9)
                        self.assertTrue(0 < at - ordered < 4000 and (most or h.lost[0][0] == "order"), (at, ordered, h.lost, h.logs))   # (known: only where Sonos' order was on its way already)
                        lost += h.lost[0][0] != "order"
                    elif not h.person:
                        self.assertEqual(len(on), 1, h.logs)  # theirs goes on, and only where it was started
                        was = self.before["lead"]
                        self.assertEqual({r for r in S.ROOMS if h.lead[r] == on[0]}, {r for r in S.ROOMS if was[r] == was[on[0]]}, h.logs)
                    self.assertEqual({r: h.q[r]["items"] for r in S.ROOMS if r not in on and h.lead[r] == r and not h.lost},
                                     {r: self.before["q"][r]["items"] for r in S.ROOMS if r not in on and h.lead[r] == r and not h.lost}, h.logs)
                    self.assertEqual((h.mute, h.vol, h.lists), (self.before["mute"], self.before["vol"], self.before["lists"]), h.logs)
                    self.assertFalse(pathlib.Path("puffs/sonostest.txt").exists())
        print(f"  {lost} of 50 starts were stopped by the test, the playlist's name {'known' if known else 'not known yet'}")
        self.assertLessEqual(lost, 2 * most)

    def test_puffs_is_picked_up_or_a_pause_is_pressed(self):
        for what in ("touch", "talk"):
            for at in range(1000, 22000, 1500):
                h = self.home(lambda h: setattr(h, "person", [(at, what)]), seed=at)
                h.begin(self.sos, h.msg())
                self.never_heard(h)
                self.as_it_was(h, why=(what, at))
        h = self.home(lambda h: setattr(h, "person", [(14000, "pause", "Loft")]))
        h.begin(self.sos, h.msg())
        self.never_heard(h)
        self.as_it_was(h)

    # ---- things that break
    def steps(self, **k):
        h = self.home(**k)
        h.step = 0
        h.begin(self.sos, h.msg(probe=1))
        return h.steps

    def test_a_restart_at_every_step(self):
        for k, lead in ((CINEMA, {}), ({}, {"Attic": "Den", "Loft": "Pantry"})):
            n = self.steps(lead=lead, **k)
            self.assertGreater(n, 15)
            for step in range(1, n + 1):
                with self.subTest((k and "cinema", step)):
                    h = self.home(lead=lead, **k)
                    h.step, h.die_at = 0, step
                    h.begin(self.sos, h.msg(probe=1))
                    if h.over:
                        continue
                    h.t_off += 15000
                    h.step = h.die_at = None
                    h.begin(self.sos)
                    self.never_heard(h)
                    self.as_it_was(h, why=("step", step))

    def test_a_second_restart_while_it_is_put_back(self):
        lead = {"Attic": "Den", "Loft": "Pantry"}
        n = self.steps(lead=lead)
        for step in range(n // 2, n, 7):
            for again in range(1, 40, 3):
                h = self.home(lead=lead)
                h.step, h.die_at = 0, step
                h.begin(self.sos, h.msg())
                if h.over:
                    continue
                h.t_off += 15000
                h.step, h.die_at = 0, again
                h.begin(self.sos)
                h.t_off += 15000
                h.step = h.die_at = None
                h.begin(self.sos)
                self.never_heard(h)
                self.as_it_was(h, why=(step, again))

    def test_puffs_never_comes_back(self):                      # the Mac does it, and only what was saved
        for k, lead in ((CINEMA, {}), ({}, {"Attic": "Den", "Loft": "Pantry"})):
            for step in range(1, self.steps(lead=lead, **k) + 1):
                with self.subTest((k and "cinema", step)):
                    h = self.home(lead=lead, **k)
                    h.step, h.die_at = 0, step
                    h.begin(self.sos, h.msg(probe=1))
                    if h.over:
                        continue
                    h.alone_for(400)
                    self.never_heard(h)
                    pathlib.Path("puffs/sonostest.txt").unlink(missing_ok=True)
                    pathlib.Path("puffs/sonostest.txt.new").unlink(missing_ok=True)
                    if h.muted_ever:
                        self.as_it_was(h, why=("step", step))
                    self.assertEqual(h.notices, [])

    def test_puffs_comes_back_after_the_mac_did_it(self):
        n = self.steps()
        for step in range(8, n, 6):
            h = self.home()
            h.step, h.die_at = 0, step
            h.begin(self.sos, h.msg())
            h.alone_for(300)
            h.mute["Attic"] = self.before["mute"]["Attic"] = 1  # they muted it themselves since
            h.step = h.die_at = None
            h.begin(self.sos)
            self.never_heard(h)
            self.as_it_was(h, why=step)

    def test_the_mac_goes_away_in_the_middle(self):
        for at in range(3000, 20000, 2500):
            h = self.home(lambda h: setattr(h, "person", [(at, "mac_off")]), seed=at)
            h.rest = 200000
            h.step, h.die_at = 0, 10 ** 9
            h.limit = 400000
            h.begin(self.sos, h.msg())
            self.never_heard(h)
            self.assertEqual({r: h.mute[r] for r in S.ROOMS}, self.before["mute"], h.logs)
            self.assertEqual((h.lead, h.lists), (self.before["lead"], self.before["lists"]), h.logs)
            h.mac_on, h.limit = True, None                       # the Mac wakes up again, hours later: Puffs tells it before it does anything
            h.t_off += 3 * 3600 * 1000
            h.mute["Pantry"] = self.before["mute"]["Pantry"] = 1
            h.step = h.die_at = None
            h.keep_state = None
            h.begin(self.sos)
            self.as_it_was(h, why=at)

    def test_the_wifi_goes_away(self):
        for long in (4000, 20000, 90000, 200000):
            for at in range(1500, 18000, 3000):
                with self.subTest((long, at)):
                    h = self.home(lambda h: setattr(h, "down", [(at, at + long)]), seed=at)
                    h.begin(self.sos, h.msg())
                    self.never_heard(h)
                    self.as_it_was(h, why=(long, at))

    def test_a_speaker_vanishes_while_muted(self):
        for at in range(1500, 18000, 3000):
            for r in ("Loft", "Den", "Attic"):
                with self.subTest((at, r)):
                    h = self.home(lambda h: h.gone.update({r: (at, at + 400000)}), seed=at)
                    h.begin(self.sos, h.msg())
                    self.never_heard(h)
                    self.assertEqual(h.mute, self.before["mute"], h.logs)
                    if "a room stopped answering" in h.logs or "rooms may still be muted" in h.logs:
                        self.assertIn("1 rooms may still be muted, asked on", h.logs)     # it is said, till it is back
                    self.assertFalse(pathlib.Path("puffs/sonostest.txt").exists(), h.logs)

    def test_a_speaker_vanishes_and_puffs_too(self):
        for k in range(self.steps() // 2, 200):
            h = self.home()
            h.step, h.die_at = 0, k
            h.begin(self.sos, h.msg())
            if h.mute["Den"]:
                break
        h.gone["Den"] = (0, h.t_off + 900000)
        h.alone_for(600)
        self.assertEqual(h.mute, {**self.before["mute"], "Den": 1})
        self.assertEqual(len(h.notices), 1)
        self.assertIn("Den", h.notices[0][1])
        h.alone_for(600)
        self.assertEqual(h.mute, self.before["mute"])

    def test_no_mac_at_all(self):
        h = self.home(lambda h: setattr(h, "mac_on", False))
        h.limit = 90000
        h.begin(self.sos, h.msg())
        self.assertIn("the Mac can't keep", h.logs)
        self.assertEqual((h.muted_ever, h.lists), (set(), self.before["lists"]))

    def test_bad_wifi_and_silent_rooms(self):                   # as the start's own tests: whatever it does, it is unheard and put back
        def weak(h):
            h.late = lambda room, a: int(h.r.lognormvariate(5.6, .8))
            h.lose = lambda room, a: h.r.random() < .08
        def slow(h):
            h.late = lambda room, a: h.r.randint(200, 700)
        def crawling(h):
            h.late = lambda room, a: h.r.randint(300, 1500)
        def late(h):
            for x in h.want:
                h.join_ms[x], h.join_no[x] = h.r.choice([0, 1000, 3000]), h.r.choice([0, 1])
        def stands(h): h.stopped = .5
        def nothing(h): h.nothing = 1
        def slow_start(h): h.slow_start = 12000
        for change in (weak, slow, crawling, late, stands, nothing, slow_start):
            played = 0
            for seed in range(12):
                with self.subTest((change.__name__, seed)):
                    h = self.home(change, seed=seed)
                    h.begin(self.sos, h.msg(probe=seed % 2))
                    self.never_heard(h)
                    if h.muted_ever:
                        self.as_it_was(h, why=(change.__name__, seed))
                    self.assertEqual((h.lists, h.mute), (self.before["lists"], self.before["mute"]), h.logs)
                    played += '"ok":true' in pathlib.Path("sonostest.log").read_text()
            print(f"  {change.__name__}: {played} of 12 proven")

    # ---- the review of 30 Dec
    def cut(self, h, at_ms, **msg):
        """Power lost at the first command after that time."""
        h.step, h.die_at = 0, 10 ** 9
        was = h.catch_up
        def catch_up():
            was()
            if h.step is not None and h.now() >= at_ms:
                h.die_at = h.step + 1
        h.catch_up = catch_up
        h.begin(self.sos, h.msg(**msg))
        del h.catch_up
        h.step = h.die_at = None
        self.assertFalse(h.over, h.logs)

    def order_at(self, **k):
        h = self.home(seed=1, **k)
        h.begin(self.sos, h.msg())
        return next(t for t, r, a in h.calls if a == "order")

    def test_the_87_seconds(self):                              # someone's music, a very slow start, and the power goes: Puffs or the Mac puts it back
        for who in ("puffs", "mac"):
            for after in range(-1500, 15000, 1500):
                for gone in (15, 60):
                    with self.subTest((who, after, gone)):
                        def change(h):
                            h.slow_start = 12000
                            h.person = [(order + after, "music", "Attic")]
                        order = self.order_at()
                        h = self.home(change, seed=1)
                        self.cut(h, order + after + 1200)
                        if who == "puffs":
                            h.t_off += gone * 1000
                            h.limit = h.t_off + 600000
                            h.begin(self.sos)
                        else:
                            h.alone_for(500)
                        self.never_heard(h)
                        self.assertEqual({r: h.mute[r] for r in S.ROOMS}, self.before["mute"], (h.logs, h.maclog))

    def test_no_word_from_the_speaker_before_the_order(self):   # 30 Dec: then it went out unrecorded, its mutes not read; the Mac unmuted into it
        order = self.order_at()
        h = self.home(seed=1)
        h.lose = lambda room, a: a == "GetZoneGroupState" and order - 1300 < h.now() < order + 150000
        h.begin(self.sos, h.msg())
        self.assertIn("before the order: no answer", h.logs)
        self.assertNotIn("order", {a for _, r, a in h.calls})
        self.never_heard(h)

    # ---- 30 Dec, evening: late starts, and no answer is never "fine"
    HOMES = (("cinema", CINEMA), ("upstairs", dict(names="Attic|Bunk Room|Loft|Pantry", rooms="upstairs", said="play it upstairs")), ("with the Den", {}))

    def test_late_starts(self):                                 # Sonos starts it 18, 28 or 45 s after the order: nobody hears it, with the power cut or not, and with speakers that freeze
        longest = {}
        for name, kind in self.HOMES:
            for how in ("slow_start", "late_play"):             # it loads and starts late; or it is loaded, and starts late
                for late in (18000, 28000, 45000):
                    for cut in (None, 3000, 12000, 26000):      # after the order
                        for frozen in (False, True):
                            with self.subTest((name, how, late, cut, frozen)):
                                order = self.order_at(**kind)
                                def change(h):
                                    setattr(h, how, late)
                                    if frozen:
                                        h.freeze = {r: [(order + a + 900 * i, order + a + 900 * i + 4000) for a in (2000, 15000, 24000, 41000)] for i, r in enumerate(("Cinema", "Loft"))}
                                h = self.home(change, seed=1, **kind)
                                h.rest = 200000
                                if cut is None:
                                    h.begin(self.sos, h.msg())
                                else:
                                    self.cut(h, order + cut)
                                    if not h.over:              # Puffs is back soon, or the Mac does it
                                        if cut == 12000:
                                            h.alone_for(400)
                                        h.t_off += 15000
                                        h.begin(self.sos)
                                self.never_heard(h)
                                self.assertEqual(h.old_heard, [], h.logs)
                                self.as_it_was(h, why=(name, how, late, cut, frozen))
                                longest[name] = max(longest.get(name, 0), h.last_unmute - h.first_mute)
        print("  muted at most", {k: f"{v // 1000} s" for k, v in longest.items()}, "with late starts")

    def test_a_second_try_hands_the_lead_on_and_the_power_goes(self):   # then the first order's music arrives under a leader that nobody had on record
        for seed in range(8):
            order = self.order_at()
            for cut in range(20500, 34000, 1500):
                with self.subTest((seed, cut)):
                    h = self.home(lambda h: setattr(h, "slow_start", 31000), seed=seed)
                    self.cut(h, order + cut)
                    if not h.over:
                        h.alone_for(400)
                        h.begin(self.sos)
                    self.never_heard(h)
                    self.as_it_was(h, why=(seed, cut))

    def test_a_leader_that_says_nothing_while_it_loads(self):   # 29 and 30 Dec: 17 to 25 s. Waited for, muted, up to a minute; one order
        for kind in (CINEMA, {}):
            for quiet in (3000, 12000, 25000, 58000, 70000):
                for takes in (0., 1.):
                    with self.subTest((len(kind), quiet, takes)):
                        h = self.home(lambda h: (setattr(h, "loads", (quiet, quiet)), setattr(h, "takes", takes)), seed=3, **kind)
                        h.begin(self.sos, h.msg())
                        self.never_heard(h)
                        self.as_it_was(h)
                        self.assertEqual(sum(a == "order" for _, _, a in h.calls), 1)
                        x = self.result()
                        self.assertEqual(x["ok"], quiet < 60000, h.logs)
                        if quiet >= 12000:
                            self.assertLess(abs(x["ms"]["leader_quiet"] - min(quiet, 60000)), 3000)
                            head, sent = next((r, t) for t, r, a in h.calls if a == "order")
                            during = [a for t, r, a in h.calls if r == head and sent + 6000 < t < sent + min(quiet, 60000) - 1000]
                            self.assertLessEqual(during.count("GetMute"), quiet // 20000, during)   # one question stays open instead (30 Dec: every 0.3 s)
                            self.assertLess(len(during), quiet / 2500, during)   # its request asks now and then too

    def test_unmuted_by_hand_while_it_loads(self):              # and power that goes meanwhile
        order = self.order_at(**CINEMA)
        for quiet in (12000, 25000):
            for after in range(3000, quiet, 4000):
                h = self.home(lambda h: (setattr(h, "loads", (quiet, 0)), setattr(h, "person", [(order + after, "volume", "Cinema")])), seed=1, **CINEMA)
                h.begin(self.sos, h.msg())
                self.never_heard(h, 2000)
                h = self.home(lambda h: setattr(h, "loads", (quiet, 0)), seed=1, **CINEMA)
                self.cut(h, order + after)
                h.t_off += 15000
                h.limit = h.t_off + 600000
                h.begin(self.sos)
                self.never_heard(h)
                self.as_it_was(h)

    def test_unmuted_right_after_the_order_on_a_speaker_that_goes_silent(self):   # it didn't hear the Stop: its music was heard 3 to 13 s once it spoke again
        order, worst = self.order_at(**CINEMA), 0
        for seed in (116, 428, 720, 774):
            for quiet in (12000, 18000, 25000, 40000):
                for after in range(1500, 3600, 300):
                    h = self.home(lambda h: h.__dict__.update(loads=(quiet, quiet), person=[(order + after, "volume", "Cinema")]), seed=seed, **CINEMA)
                    h.begin(self.sos, h.msg())
                    worst = max(worst, sum(b - a for a, b, _ in h.audible))
        print(f"  unmuted right after the order, it was heard at most {worst} ms")
        self.assertLess(worst, 3000)

    def test_a_lost_open_question_hides_nothing(self):     # its first one, or the first two, never arrive: heard no longer than when it was asked again and again
        order, worst = self.order_at(**CINEMA), 0
        for lost in (1, 2):
            for after in range(3000, 24000, 3000):
                def change(h):
                    left = [lost]
                    def lose(r, a):                    # (the test's own only: task 2)
                        mine = a == "open" and ctypes.c_int.in_dll(h.c, "sim_task").value == 2
                        left[0] -= mine
                        return mine and left[0] >= 0
                    h.__dict__.update(loads=(25000, 0), lose=lose, person=[(order + after, "volume", "Cinema")])
                h = self.home(change, seed=1, **CINEMA)
                h.begin(self.sos, h.msg())
                self.assertIn("said nothing for", h.logs)
                worst = max(worst, sum(b - a for a, b, _ in h.audible))
        print(f"  with open questions lost it was heard at most {worst} ms")
        self.assertLess(worst, 2000)

    def test_the_record_of_questions(self):                     # who asked which room what, how it went and how long it took: by number, no names
        h = self.home(lambda h: setattr(h, "loads", (20000, 0)), seed=3)
        h.begin(self.sos, h.msg())
        t = next(p for p in pathlib.Path(".").rglob("sonosasks.log")).read_text()
        self.assertGreater(len(t.splitlines()), 100)
        self.assertLess(len(t), 80000)
        for r in S.ROOMS:
            self.assertNotIn(r, t)
        self.assertNotIn("192.168", t)
        self.assertNotIn("RINCON", t)

    def test_a_mute_that_isnt_known_stops_the_music(self):      # and Play is never sent into it
        for kind in (CINEMA, {}):
            for stopped in (0., 1.):
                order = self.order_at(**kind)
                room = "Cinema" if kind else "Attic"
                h = self.home(lambda h: setattr(h, "stopped", stopped), seed=1, **kind)
                h.lose = lambda r, a: a == "GetMute" and r == room and order + 300 < h.now() < order + 40000
                h.begin(self.sos, h.msg())
                self.assertIn("a room didn't say whether it is still muted", h.logs)
                sent = next(t for t, _, a in h.calls if a == "order")
                self.assertLess(next(t for t, r, a in h.calls if a == "Stop" and t > sent), sent + 5000)
                self.assertEqual([t for t, _, a in h.calls if a == "Play"], [])
                self.never_heard(h)
                self.as_it_was(h)

    def test_an_answer_that_cant_be_read_means_no_run(self):
        def tv(h): h.q["Cinema"].update(uri="x-sonos-htastream:X:spdif"), h.tv.update(Cinema=33554434), setattr(h, "odd", lambda r, a, x: {"CurrentURI": None} if a == "GetMediaInfo" and r == "Cinema" else None)
        def tv2(h): h.q["Cinema"].update(uri="x-sonos-htastream:X:spdif"), h.tv.update(Cinema=33554434), setattr(h, "odd", lambda r, a, x: {"HTAudioIn": None} if a == "GetZoneInfo" else None)
        def alarm(h): h.alarms.append(("14:20:00", 1)), setattr(h, "odd", lambda r, a, x: {"CurrentAlarmList": "<Alarms>@CUT@"} if a == "ListAlarms" else None)
        def state(h): h.odd = lambda r, a, x: {"CurrentTransportState": "PLAY"} if a == "GetTransportInfo" and r == "Pantry" else None
        for change in (tv, tv2, alarm, state):
            with self.subTest(change.__name__):
                h = self.home(change)
                h.begin(self.sos, h.msg())
                self.assertEqual((h.orders, h.muted_ever), (0, set()), h.logs)

    def test_a_room_that_doesnt_say_whether_it_plays_is_never_regrouped(self):
        for at in range(2000, 7000, 500):
            with self.subTest(at):
                h = self.home(lambda h: setattr(h, "person", [(at, "music", "Attic")]))
                h.lose = lambda r, a: a == "GetTransportInfo" and r == "Attic" and h.sounds("Attic") and h.now() < 20000
                h.begin(self.sos, h.msg(probe=1))
                self.assertEqual([x for x in h.lost if x[0] != "order"], [], h.logs)
                self.assertEqual(h.mute, self.before["mute"])

    def test_what_isnt_known_at_the_end_is_said(self):
        h = self.home()
        h.odd = lambda r, a, x: {"Result": "<DIDL><contai@CUT@"} if a == "Browse" and x.get("ObjectID") == "SQ:" and any(c[2] == "order" for c in h.calls) and h.now() < 160000 else None
        h.begin(self.sos, h.msg())
        self.assertFalse(self.result()["restored"]["lists_gone"])   # (the list of playlists was cut short)
        self.assertIn("a helper playlist is left", h.logs)
        self.assertEqual(h.lists, self.before["lists"])   # looked at again later, and gone
        h = self.home()
        h.lose = lambda r, a: a == "GetVolume" and r == "Loft" and any(c[2] == "Stop" for c in h.calls)
        h.begin(self.sos, h.msg())
        self.assertGreater(self.result()["restored"]["volumes_not_known"], 0)
        self.assertIn("a volume isn't known", h.logs)

    def test_an_order_that_arrives_after_the_restore(self):
        for slow in (6000, 12000, 20000, 28000, 40000, 60000, 80000):
            for person in (None, "touch", "volume"):
                with self.subTest((slow, person)):
                    order = self.order_at()
                    def change(h):
                        h.slow_start = slow
                        h.person = [(order + 800, person, "Loft")[:3 if person == "volume" else 2]] if person else []
                    h = self.home(change, seed=1)
                    h.rest = 200000
                    h.begin(self.sos, h.msg())
                    self.never_heard(h, 0 if slow < 60000 else 2000)   # (60 s after the order the rooms can be heard again: then all are muted, one by one, and it is stopped)
                    self.before["vol"]["Loft"] += 2 * (person == "volume")
                    self.as_it_was(h, why=(slow, person))

    def test_a_station_instead_of_a_playlist(self):
        for change in ({}, {"person": [(16000, "touch")]}, {"person": [(16000, "volume", "Loft")]}, {"slow_start": 12000, "person": [(12000, "touch")]}):
            for named in (True, False):
                with self.subTest((change, named)):
                    h = self.home(lambda h: (h.__dict__.update(copy.deepcopy(change)), setattr(h, "station", True), setattr(h, "names_known", named)), seed=3)
                    h.rest = 200000
                    h.begin(self.sos, h.msg())
                    self.never_heard(h, 1000 if "volume" in str(change) else 0)
                    self.before["vol"]["Loft"] += 2 * ("volume" in str(change))
                    self.as_it_was(h, why=change)

    def test_an_old_record_only_unmutes(self):
        for who in ("puffs", "mac"):
            for hours, known in ((3, True), (0, False)) if who == "puffs" else ((3, True),):
                for since in ("quiet", "mine", "plays"):
                    with self.subTest((who, hours, known, since)):
                        h = self.home(seed=1)
                        self.cut(h, 17000)
                        self.assertTrue(any(h.mute[r] for r in S.UP.split("|")))
                        if hours:
                            h.t_off += hours * 3600000
                        for r in S.ROOMS:                       # what was the test's has long ended
                            h.q[r].update(state="STOPPED", at=None)
                        if since != "quiet":
                            h.do_music("Loft")
                            h.q["Loft"]["state"] = "PLAYING" if since == "plays" else "PAUSED_PLAYBACK"
                        q, lead, calls = copy.deepcopy(h.q), dict(h.lead), len(h.calls)
                        h.clock_known, h.rest = known, 400000
                        h.keep_state = None                     # the Mac has restarted too
                        if who == "puffs":
                            h.mac_on = False
                            h.limit = h.t_off + 600000
                            h.begin(self.sos)
                        else:
                            h.alone_for(900)
                        sent = {a for _, r, a in h.calls[calls:] if a not in S.READS}
                        self.assertLessEqual(sent, {"SetMute", "DestroyObject"}, h.logs)
                        self.assertEqual((h.lead, [x["items"] for x in h.q.values()]), (lead, [x["items"] for x in q.values()]))
                        if since != "plays":
                            self.assertEqual(h.lists, self.before["lists"])
                        if since == "plays":                    # not even theirs is unmuted while it plays: it is said
                            self.assertEqual({r for r in S.ROOMS if h.mute[r]}, {r for r in S.ROOMS if lead[r] == lead["Loft"]}, (h.logs, h.maclog))
                        else:
                            self.assertEqual(h.mute, self.before["mute"], (h.logs, h.maclog))

    def test_a_queue_chosen_since_stays(self):
        for who in ("puffs", "mac"):
            for at in (9000, 13000, 17000, 24000):
                for room in ("Loft", "Attic"):
                    with self.subTest((who, at, room)):
                        h = self.home(seed=1)
                        self.cut(h, at)
                        h.t_off += 20000
                        h.do_music(room)
                        c = h.lead[room]
                        h.q[c]["state"] = "PAUSED_PLAYBACK"
                        items = h.q[c]["items"]
                        h.begin(self.sos) if who == "puffs" else h.alone_for(400)
                        self.never_heard(h)
                        self.assertEqual(h.q[c]["items"], items, (h.logs, h.maclog))
                        self.assertEqual(h.mute, self.before["mute"], (h.logs, h.maclog))

    def test_a_real_request_goes_ahead(self):
        for at in range(1000, 30000, 1900):
            for wait in (0, 1500, 6000):
                with self.subTest((at, wait)):
                    h = self.home(lambda h: setattr(h, "person", [(at, "request", 1, "upstairs", "my songs", wait)]), seed=at)
                    h.rest = 120000
                    h.begin(self.sos, h.msg(lead="Attic"))
                    self.never_heard(h)
                    self.assertFalse(h.person, h.logs)
                    self.assertIn(h.request_result, (5,) if wait > 1500 else (5, 6), (h.request_result, h.logs))    # it plays
                    on = [r for r in S.ROOMS if h.q[h.lead[r]]["items"] is S.REQ or h.q[h.lead[r]]["items"] == S.REQ]
                    self.assertLessEqual({"Attic", "Bunk Room", "Loft", "Pantry"}, set(on), h.logs)
                    self.assertTrue(all(h.sounds(r) for r in on))
                    self.assertEqual(h.mute, self.before["mute"], h.logs)
                    self.assertEqual(h.lists, self.before["lists"])
                    self.assertFalse(h.lost, (h.lost, h.logs))

    def test_a_request_in_a_talk_waits_for_its_end(self):
        for at in (6000, 12000, 18000):
            h = self.home(lambda h: setattr(h, "person", [(at, "request", 2, "upstairs", "my songs", 0)]), seed=at)
            h.begin(self.sos, h.msg())
            self.assertEqual((h.person, h.request_result), ([], 1), (h.request_text, h.logs))    # it waits, as ever; not dropped
            self.assertNotIn("A talk began", h.request_text)
            self.never_heard(h)

    def test_louder_on_puffs_while_it_winds_down(self):
        for at in range(8000, 24000, 1500):
            h = self.home(lambda h: setattr(h, "person", [(at, "touch"), (at + 1, "request", 3, "Loft", "", 0)]), seed=at)
            h.begin(self.sos, h.msg())
            self.assertIsNotNone(h.pressed, h.logs)
            self.assertNotEqual(h.vol["Loft"], self.before["vol"]["Loft"])   # it went through (from the 0 that this Music shows)
            self.never_heard(h)
            self.before["vol"] = h.vol
            self.as_it_was(h)

    def test_its_request_sets_no_volume(self):    # the test puts none back: whatever its request comes to do one day, none goes out (the home fails at one)
        for step in (0, 1):                       # as it searches, and as it orders
            with self.subTest(step):
                h = self.home()
                cloud = h.cloud
                def louder(kind, group):
                    if kind == step:
                        h.c.sd_miss.restype = ctypes.c_char_p
                        self.assertEqual(ctypes.c_int.in_dll(h.c, "sim_task").value, 3)   # its own request
                        self.assertFalse(h.c.sd_svol(b"Loft", 30) & 255)
                        self.assertIn(b"the silent test sets no volume", h.c.sd_miss())
                        h.calls.append((0, "Loft", "order"))       # (seen below: it was tried)
                    return cloud(kind, group)
                h.cloud = louder
                h.begin(self.sos, h.msg())
                self.never_heard(h)
                self.as_it_was(h)
                self.assertIn((0, "Loft", "order"), h.calls)
                self.assertIn("it played", h.logs)

    def test_no_tv_is_taken(self):
        order = self.order_at(**CINEMA)
        for before in range(-6000, 9000, 700):
            with self.subTest(before):
                h = self.home(lambda h: setattr(h, "person", [(order + before, "tv", "Cinema")]), seed=1, **CINEMA)
                h.begin(self.sos, h.msg())
                self.never_heard(h)
                self.assertEqual(h.mute, self.before["mute"], h.logs)
                if h.lost and h.lost[0][0] == "SetAVTransportURI":   # it came on between the last look and the command of the restore
                    self.assertLess(h.lost[0][1], 200)
                elif h.lost and h.lost[0][0] in ("Stop", "Pause", "RemoveAllTracksFromQueue"):   # in the very second in which the test, over, stops its own music there
                    self.assertTrue(before > 0 and h.lost[0][1] < 200, (before, h.lost, h.logs))   # on its way already
                elif h.lost:                                    # the order was already on its way as it came on: Sonos' own doing
                    self.assertEqual(h.lost[0][0], "order", (before, h.lost, h.logs))
                    self.assertGreater(before, -1500)
                else:
                    self.assertTrue(h.q["Cinema"]["uri"].startswith("x-sonos-htastream"), (before, h.logs))

    def test_stop_comes_first(self):
        h = self.home(seed=1)
        h.begin(self.sos, h.msg())
        self.assertIn("Stop", {a for _, r, a in h.calls})
        self.assertNotIn("Pause", {a for _, r, a in h.calls})
        self.cut(h := self.home(seed=1), self.order_at() + 5000)
        h.alone_for(400)
        sent = [a for _, r, a in h.calls if r.startswith("Mac/")]
        self.assertIn("Stop", sent)
        self.assertNotIn("Pause", sent)

    def test_a_volume_moved_in_an_app_ends_it(self):
        worst = 0
        for r in S.UP.split("|"):
            for at in range(5000, 32000, 2100):
                h = self.home(lambda h: setattr(h, "person", [(at, "app_volume", r)]), seed=at)
                h.begin(self.sos, h.msg())
                self.never_heard(h)
                if h.played_then:
                    stop = next((t for t, x, a in h.calls if t > at and a == "Stop"), None)
                    worst = max(worst, (stop or at) - at)
                self.before["vol"][r] += 3 * (not h.person)
                self.as_it_was(h)
        print(f"  the music was stopped at most {worst} ms after a volume was moved in an app")
        self.assertLess(worst, 7500)                # (muted all the while: a volume moved in an app doesn't lift that)

    def test_a_group_that_someone_changed_stays(self):
        joined = 0
        for what in (("regroup", "Pantry", "Cinema"), ("regroup", "Cinema", "Loft"), ("regroup", "Den", "Cinema"), ("out", "Attic")):
            for at in range(3000, 27000, 1700):
                with self.subTest((what, at)):
                    h = self.home(lambda h: setattr(h, "person", [(at, *what)]), seed=at)
                    h.begin(self.sos, h.msg())
                    ms = sum(b - a for a, b, _ in h.audible)
                    joined = max(joined, ms)
                    self.never_heard(h, 2500 if what[1:] == ("Cinema", "Loft") else 0)   # (that room was never muted: it isn't the test's)
                    self.assertEqual((h.mute, h.lists), (self.before["mute"], self.before["lists"]), h.logs)
                    if h.person or what[0] == "out":
                        self.assertEqual(h.lead, self.before["lead"], h.logs)
                    else:
                        a, b = what[1:]
                        self.assertEqual(h.lead[a], h.lead[b], h.logs)
        print(f"  a room that someone puts into the test's group hears it at most {joined} ms")

    def test_the_same_playlist_as_was_loaded(self):            # its first song is the old queue's: told by the empty moment, or by its name
        for named in (True, False):
            def change(h):
                h.names_known = named
                h.q["Loft"].update(items=S.NEW[:], songs=50)
            h = self.home(change, seed=2)
            h.begin(self.sos, h.msg())
            self.assertEqual({r for r in S.ROOMS if h.sounds(r)}, set(), h.logs)
            self.as_it_was(h, why=named)

    def test_the_same_playlist_by_hand(self):                 # somebody starts the very playlist of the test: Sonos can't tell the two apart
        known, stopped = self.known(), 0
        for at in range(1500, 40000, 1400):
            with self.subTest(at):
                h = self.home(lambda h: setattr(h, "person", [(at, "same", "Loft")]), seed=at)
                pathlib.Path("puffs/sonostest.known").write_text(known)
                h.begin(self.sos, h.msg())
                self.assertEqual(h.mute, self.before["mute"], h.logs)
                order = next((t for t, r, a in h.calls if a == "order"), 10 ** 9)
                if h.lost:                                      # only while the test's own is out or plays
                    self.assertGreater(at, order - 1500, (at, h.lost, h.logs))
                    stopped = max(stopped, h.lost[0][1])
        print(f"  the test's own playlist, started by hand in the middle, was stopped after at most {stopped} ms")

    def test_play_pressed_again(self):                        # after the test's Stop, on what is loaded: a person's, whatever it is
        for at in range(24000, 40000, 1300):
            with self.subTest(at):
                h = self.home(lambda h: setattr(h, "person", [(at, "resume", "Loft")]), seed=at)
                h.begin(self.sos, h.msg())
                self.assertEqual(h.mute, self.before["mute"], h.logs)
                if h.q["Loft"].get("mine"):
                    self.assertTrue(h.lost == [] or h.lost[0][1] < 400, (h.lost, h.logs))

    def test_a_request_in_the_middle_of_the_restore(self):    # it came, played and was over between two looks: the old plan doesn't count any more
        for seed in (0, 20280, 1, 2):
            h = self.home(lambda h: setattr(h, "person", [(9763, "request", 1, "upstairs", "my songs", 0)]), seed=seed)
            h.begin(self.sos, h.msg())
            self.never_heard(h)
            self.assertEqual((h.lost, h.mute), ([], self.before["mute"]), h.logs)
            self.assertTrue(any("asked" in (q["items"] or [""])[0] and q["state"] == "PLAYING" for q in h.q.values()), h.logs)

    def test_a_request_elsewhere_doesnt_free_the_tests_room(self):   # the test's own order is still out, for another room
        for slow in (0, 12000):
            h = self.home(lambda h: h.__dict__.update(slow_start=slow, names_known=False, person=[(12368, "request", 1, "upstairs", "my songs", 0)]), seed=31284, **CINEMA)
            h.begin(self.sos, h.msg())
            self.never_heard(h)
            self.assertEqual(h.mute, self.before["mute"], h.logs)

    def test_its_room_is_put_into_another_group(self):        # and then its music arrives, there
        for at in (9000, 13664, 16000):
            h = self.home(lambda h: h.__dict__.update(slow_start=12000, person=[(at, "regroup", "Cinema", "Loft")]), seed=20137, **CINEMA)
            h.begin(self.sos, h.msg())
            self.assertEqual((h.mute, h.lead["Cinema"]), (self.before["mute"], h.lead["Loft"]), h.logs)
            self.assertEqual([x for x in h.calls if x[1] == "Loft" and x[2] not in S.READS], [], h.logs)   # never the test's, so nothing is sent there
            on = h.tests(h.q["Loft"]) and h.sounds("Loft")
            self.assertEqual(self.result()["plays_elsewhere"], on, h.logs)

    def test_a_second_try_as_it_is_stopped(self):            # both of its orders may still bring music
        h = self.home(lambda h: (h.__dict__.update(slow_start=25000), h.gone.__setitem__("Den", (19189, 319189))), seed=62835, **CINEMA)
        h.begin(self.sos, h.msg())
        self.never_heard(h, 1500)
        self.assertFalse(any(h.sounds(r) for r in S.ROOMS), h.logs)
        self.assertEqual(h.mute, self.before["mute"], h.logs)

    def test_a_request_while_its_order_is_still_out(self):   # the request puts the rooms under the very leader where the test's music then arrives
        worst = 0
        for slow in (0, 12000, 25000):
            for at in range(17000, 33000, 2500):
                with self.subTest((slow, at)):
                    h = self.home(lambda h: h.__dict__.update(slow_start=slow, person=[(at, "request", 1, "upstairs", "my songs", 4000)]), seed=at)
                    h.begin(self.sos, h.msg())
                    worst = max(worst, sum(b - a for a, b, _ in h.audible))
                    self.never_heard(h, 3000)
                    self.assertEqual(h.mute, self.before["mute"], h.logs)
        print(f"  a request while the test's order was still out: its music was heard at most {worst} ms")

    def test_a_helper_playlist(self):
        h = self.home(lambda h: setattr(h, "no_save", "Loft"))    # refused: nothing is ever muted, and none stays
        h.begin(self.sos, h.msg())
        self.assertEqual((h.muted_ever, h.orders), (set(), 0))
        self.assertIn("not run: what is loaded can't be loaded again", h.logs)
        self.as_it_was(h)
        h = self.home(lambda h: setattr(h, "no_delete", True))   # one that can't be deleted
        h.rest = 1000
        h.begin(self.sos, h.msg())
        n = len(h.lists)
        self.assertGreater(n, 1)
        self.assertEqual({r for r in S.ROOMS if h.mute[r]} - {r for r in S.ROOMS if self.before["mute"][r]}, set())
        self.assertTrue(pathlib.Path("puffs/sonostest.left").exists())
        for k in range(3):                                       # no other run before it is gone, so they never pile up
            h.t_off += 1000
            h.person, h.audible, h.last_note = [], [], None
            h.begin(self.sos, h.msg(id=f"t{k + 2}"))
            self.assertEqual((len(h.lists), h.orders), (n, 0), h.logs)
            self.assertIn("the helper playlist of an earlier test can't be deleted yet", h.logs)
        h.no_delete = False
        h.begin(self.sos)                                        # the next start of Puffs
        self.assertEqual(h.lists, self.before["lists"], h.logs)
        self.assertFalse(pathlib.Path("puffs/sonostest.left").exists())
        h = self.home(lambda h: setattr(h, "no_delete", True), seed=1)   # and as the Mac puts it back
        self.cut(h, 17000)
        h.alone_for(400)
        self.assertEqual(h.mute, self.before["mute"])
        self.assertTrue(pathlib.Path("mac.left").exists())
        h.no_delete = False
        h.alone_for(1300)
        self.assertEqual((h.lists, pathlib.Path("mac.left").exists()), (self.before["lists"], False), h.maclog)

    def test_its_hooks_are_in_the_firmware(self):
        m, d, s = ((FW / f).read_text() for f in ("music.c", "sonos_direct.c", "sync.c"))
        for t in ("!sd_group_muted(&plays)) { r = 0; if (plays) sonos_test_person(); else sonos_test_lifted(); }", "sonos_test_boot();", "sonos_test_head(HEAD_START_MS)"):
            self.assertIn(t, m)
        self.assertIn("sonos_test_lead()", d)
        self.assertIn('.uri = "/api/musictest"', s)
        self.assertIn("if (!sync_authorized_signed_only(req)) return ESP_OK;\n    char *msg", s)
        t = (FW / "sonos_test.c").read_text()
        for never in ("SetVolume", "SetGroup", "SetRelative"):
            self.assertNotIn(never, t)
        self.assertNotIn("Volume\"", (FW.parents[1] / "companion/puffs_sonos_test.py").read_text())

    def test_who_changed_a_group_is_said_only_when_it_shows(self):   # 30 Dec: "a person started" after nobody had touched anything: the test's own old command, done late
        said = {}
        for what in (("regroup", "Cinema", "Attic"), ("out", "Attic")):   # a room from outside is a person for sure; one of its own may be its own late command
            for at in range(20000, 80000, 4000):
                h = self.home(lambda h: h.person.append((at, *what)), seed=at, **dict(self.HOMES)["upstairs"])
                h.begin(self.sos, h.msg())
                text = "".join(l for l in h.logs.split("\n") if "stopped:" in l)
                for words in ("a group was changed", "a group changed, not known why"):
                    if words in text: said[what[0], words] = said.get((what[0], words), 0) + 1
        print("  who changed a group:", said)
        self.assertTrue(said.get(("regroup", "a group was changed")), said)
        self.assertNotIn(("regroup", "a group changed, not known why"), said)
        self.assertNotIn(("out", "a group was changed"), said)

    def test_starts_that_once_went_wrong(self):    # found by silent_faults.py: a leader that changed right before a cut, rooms that joined long after, a queue handed on
        any_order = os.environ.get("SILENT_ORDER") or str(random.randrange(100000))   # the order of Python's sets decides too: another one each time, said when it fails
        for mode, seeds in (("with", "4300435 4301328 4401987 6201835 8102080 8204602 8302392 9201277 10101788 10105814"),
                            ("without", "2201814 4101187 4201417 6200678 8103095 8204000 8303654"), ("cinema", "8204646")):
            r = subprocess.run([sys.executable, "-W", "ignore", str(pathlib.Path(__file__).with_name("silent_faults.py")), mode, "seeds", *seeds.split()], capture_output=True, text=True,
                               env={**os.environ, "PYTHONHASHSEED": any_order})
            self.assertEqual(r.returncode, 0, f"again with: SILENT_ORDER={any_order} (mode {mode})\n" + r.stdout[-1500:] + r.stderr[-500:])
        for order, mode, seed in (("84", "with", "7904296"), ("62", "with", "11204783"), ("32", "with", "11306249"), ("15", "with", "20101093"),
                                  ("0", "with", "9313264"), ("0", "with", "8201085"), ("2", "without", "9700601137"), ("0", "without", "9700402537"), ("0", "without", "9700404895"), ("5", "cinema", "9910204950"), ("0", "without", "9910507878"),
                                  ("72", "without", "14002502741"), ("61", "without", "14001305325"), ("60", "with", "34006002963")):   # (these need Python's set order too)
            r = subprocess.run([sys.executable, "-W", "ignore", str(pathlib.Path(__file__).with_name("silent_faults.py")), mode, "seeds", seed], capture_output=True, text=True,
                               env={**os.environ, "PYTHONHASHSEED": order})
            self.assertEqual(r.returncode, 0, f"order {order}, mode {mode}, seed {seed}\n" + r.stdout[-1500:] + r.stderr[-500:])

    def test_nothing_leaves_after_the_stop(self):  # 30 Dec: a second order went out 61 ms after it, and its music came once the first room was unmuted
        for opening in ((100, 0), (700, 400), (0, 3000)):
            for at in range(14000, 62000, 3000):       # a room that can't say whether it is muted stops it: while they group, search, join, wait and try again
                with self.subTest((opening, at)):
                    def change(h):
                        h.opening, h.slow_start = opening, 29000
                        h.gone["Pantry"] = (at, at + 25000)
                    h = self.home(change, seed=at)
                    h.begin(self.sos, h.msg())
                    self.assertEqual(h.late_out, [], h.logs)
                    self.never_heard(h)
                    self.as_it_was(h)

    def test_only_its_joining_counts_as_the_tests_while_the_worker_rests(self):   # left on, a finger's volume would be refused after a test (sonos_test_leaves)
        m = (pathlib.Path(__file__).resolve().parents[2] / "firmware/main/music.c").read_text()
        w = m[m.index("static void worker(void *arg)"):]
        steps = [w.index(x) for x in ("atomic_store(&s_test_job, false);", "atomic_store(&s_test_job, join_test);", "sd_join_step();")]
        self.assertEqual(steps, sorted(steps))
        self.assertTrue(w[steps[2]:].split("\n")[1].strip().startswith("atomic_store(&s_test_job, false);"))
        self.assertEqual(w.count("atomic_store(&s_test_job"), 3)

    def test_the_report_comes_from_the_speakers(self):   # the Mac says that it was put back: Puffs asks them all the same
        for then, words in ((None, "groups and queues as they were"), ("group", "NOT as they were"), ("queue", "NOT as they were"), ("silent", "NOT known")):
            h = self.home()
            self.cut(h, 25000)
            h.alone_for(1500)
            self.assertEqual((h.lead, h.mute), (self.before["lead"], self.before["mute"]), h.maclog)
            if then == "group":
                h.lead["Attic"] = "Loft" if h.lead["Attic"] != "Loft" else "Pantry"
            if then == "queue":
                h.q["Loft"]["items"].pop()
            if then == "silent":
                h.lose = lambda r, a: a == "GetZoneGroupState"
            h.limit = h.t_off + 900000
            h.begin(self.sos)
            r = self.result()["restored"]
            self.assertTrue(r["by_mac"])
            self.assertIn(words, h.logs.rsplit("put back in", 1)[-1], then)
            self.assertEqual((r["groups_and_queues"], r["rooms_not_as_before"] > 0, r["rooms_not_known"] > 0), (then is None, then in ("group", "queue"), then == "silent"), (then, r))


if __name__ == "__main__":
    unittest.main()
