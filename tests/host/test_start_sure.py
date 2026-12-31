"""30 Dec: a request for the upstairs rooms asked every room till all agreed, one of them missed one question on weak Wi-Fi, and nothing
was ever ordered or tried again. Now only the leader is waited for, the others join as it goes on, and a request is tried for a
minute. The real sonos_direct.c and music.c against a made-up home (start_world.py). Nothing goes to any speaker."""
import re
import ctypes
import pathlib
import subprocess
import sys
import tempfile
import unittest

import start_world as W

FW = W.HERE.parents[1] / "firmware/main"
PLAYS = 5


class Start(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.so = W.build(FW, pathlib.Path(cls.tmp.name))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_(self, kind="all is well", seed=0, change=None, **k):
        w = W.world(kind, seed)
        w.stopped = w.nothing = 0
        if change:
            change(w)
        w.run(self.so, **k)
        for r in W.ROOMS:
            self.assertNotIn(r, w.log)                           # never a room in the log
        self.assertIsNone(w.den_at, (kind, seed, w.log))         # the ask-first room never sounds
        self.assertFalse(w.den_joined)
        return w

    def test_the_ask_first_room_never_sounds_wherever_it_is(self):
        for where, lead in W.PLACES.items():
            for how in ("", "stuck", "own"):                     # it never leaves; it goes on with its own old queue once out
                for kind in ("all is well", "lost answers", "rooms join late", "Wi-Fi switches while grouping"):
                    for seed in range(4):
                        def change(w):
                            w.lead = {**{r: r for r in W.ROOMS}, **lead}
                            for q in w.q.values():
                                q["state"] = "STOPPED"
                            if how == "own":                     # the group plays something as they ask
                                w.q[w.lead["Den"]]["state"] = "PLAYING"
                            w.den_was = w.sounds("Den")
                            if how:
                                setattr(w, how, {"Den"})
                        with self.subTest((where, how, kind, seed)):
                            w = self.run_(kind, seed, change)
                            if kind == "all is well":
                                self.assertIsNotNone(w.plays_at, w.log)

    def test_this_mornings_sequence(self):
        got = [self.run_("this morning", s) for s in range(40)]
        self.assertGreaterEqual(sum(w.plays_at is not None for w in got), 38)

    def test_most_starts_and_only_one_order(self):
        for kind, least in (("all is well", 30), ("a room never answers", 30), ("rooms join late", 28), ("Wi-Fi switches while grouping", 29),
                            ("Wi-Fi switches as the order goes out", 29), ("lost answers", 26), ("slow answers, 0.1 to 5 s", 22)):
            got = [self.run_(kind, s) for s in range(30)]
            self.assertGreaterEqual(sum(w.plays_at is not None for w in got), least, kind)
            self.assertLessEqual(max(w.orders for w in got), 2, kind)
            self.assertLess(max(w.plays_at or 0 for w in got), 90000, kind)

    def test_a_station_counts_as_music(self):       # also the one that was loaded there before, and stood still
        S = "x-sonosapi-radio:quiet"
        for before in ("a queue", "another station", "the same station"):
            for stood in (0, 1):                     # 1: loaded, but it stands still (the same one again: as if nothing came, so one more order)
                for seed in range(6):
                    def change(w):
                        w.station, w.stopped = S, stood and before != "the same station"
                        for q in w.q.values():
                            q.update(state="STOPPED", **({} if before == "a queue" else {"uri": S if before[4:] == "same station" else S + "2"}))
                    with self.subTest((before, stood, seed)):
                        w = self.run_(seed=seed, change=change)
                        self.assertEqual((w.end, w.orders, sum(a == "Play" for _, _, a in w.calls)), (PLAYS, 1, int(stood and before != "the same station")), w.log)
                        self.assertIn("something new plays" if not stood or before == "the same station" else "Play sent once", w.log)

    def quiet(self, w):                            # what was asked while the leader said nothing: (of whom, how often)
        return [(r == x, a) for x, f, to in w.frozen for t, r, a in w.calls if f <= t < to]

    def test_a_leader_that_loads_says_nothing_and_is_waited_for(self):
        for ms in (3000, 10000, 17000, 19000, 25000, 29000):
            for station in (None, "x-sonosapi-radio:quiet"):
                for seed in range(6):
                    def change(w): w.loads, w.station = [ms], station
                    with self.subTest((ms, station, seed)):
                        w = self.run_(seed=seed, change=change)
                        self.assertEqual((w.end, w.orders, sum(a == "Play" for _, _, a in w.calls)), (PLAYS, 1, 0), w.log)
                        asked = self.quiet(w)
                        self.assertTrue(all(his and a == "GetTransportInfo" for his, a in asked), asked)   # one kind of question, to that one alone
                        self.assertLessEqual(len(asked), 3 + ms / 4500)
                        self.assertLess(w.ended - w.frozen[0][2], 6500, w.log)   # a question sent just before (2.5 s), a rest, and the look

    def test_silent_and_then_nothing_loaded_gets_a_second_order(self):   # 29 Dec: 19 s, then its old queue
        for ms in (3000, 19000, 28000):
            for seed in range(8):
                def change(w):
                    w.loads, w.nothing = [ms, 2000], 1
                    for q in w.q.values(): q["state"] = "STOPPED"   # (music that goes on there is left alone)
                    cloud = w.cloud
                    def second(kind, group):
                        if kind == 1 and w.frozen: w.nothing = 0
                        return cloud(kind, group)
                    w.cloud = second
                with self.subTest((ms, seed)):
                    w = self.run_(seed=seed, change=change)
                    self.assertEqual((w.end, w.orders), (PLAYS, 2), w.log)
                    self.assertTrue(all(his and a == "GetTransportInfo" for his, a in self.quiet(w)))
                    self.assertGreaterEqual(w.frozen[1][1], w.frozen[0][2])           # never while it said nothing
                    self.assertNotEqual(w.frozen[0][0], w.frozen[1][0])               # another room leads then

    def test_the_same_with_one_answer_in_five_lost(self):       # 30 Dec: started in 1 of 100, now about 9 of 10; never a third order, none past the limit
        plays, n = 0, 60
        for seed in range(n):
            def change(w):
                w.loads, w.nothing = [19000, 2000], 1
                for q in w.q.values(): q["state"] = "STOPPED"
                cloud, w.sent = w.cloud, []
                def second(kind, group):
                    if kind == 1:
                        w.calls.append((w.now(), "", "ORDER"))
                        if w.frozen: w.nothing = 0
                    return cloud(kind, group)
                w.cloud = second
            w = self.run_("lost answers", seed, change)
            sent = [t for t, _, a in w.calls if a == "ORDER"]
            self.assertLessEqual(len(sent), 2, w.log)
            if len(sent) == 2:
                self.assertGreaterEqual(sent[1], w.frozen[0][2], w.log)   # never while it said nothing
                self.assertLess(sent[1] - sent[0], 85000, w.log)
            plays += w.plays_at is not None
        self.assertGreaterEqual(plays, n * .8)

    def test_a_clear_error_isnt_waited_for(self):
        took = {}
        for error in ("OK", "ERROR_OCCURRED"):
            def change(w):
                w.nothing = 1
                cloud = w.cloud
                def fails(kind, group):
                    if kind == 1:
                        for q in w.q.values(): q["status"] = error
                    return cloud(kind, group)
                w.cloud = fails
            w = self.run_(seed=3, change=change)
            self.assertEqual("says that it couldn't play it" in w.log, error != "OK", w.log)
            self.assertEqual(w.orders, 2, w.log)
            took[error] = w.ended
        self.assertLess(took["ERROR_OCCURRED"] + 8000, took["OK"])

    def test_a_turn_of_the_volume_isnt_held_up_for_the_whole_wait(self):   # it waits in the worker's queue: from 15 s on short looks listen instead
        took = {}
        for waits in (0, 1):
            def change(w): w.loads = [28000]
            w = self.run_(change=change, meanwhile=[(9000, lambda c: c.waits(waits))])
            self.assertEqual((w.end, w.orders), (PLAYS, 1), w.log)
            took[waits] = int(re.search(r"listened (\d+) ms", w.log)[1])
        self.assertGreater(took[0], 25000)
        self.assertLess(took[1], 20000)

    def test_a_press_ends_the_wait_at_once(self):
        def change(w): w.loads = [28000]
        w = self.run_(change=change, meanwhile=[(16000, lambda c: c.other())])
        self.assertLess(w.ended, 19500, w.log)             # the question on its way (2.5 s) is the last one
        self.assertEqual(w.orders, 1)

    def test_loaded_but_standing_still_gets_one_play(self):
        def still(w): w.stopped = 1
        for seed in range(10):
            w = self.run_(seed=seed, change=still)
            self.assertEqual((w.end, sum(a == "Play" for _, _, a in w.calls)), (PLAYS, 1), w.log)
            self.assertIn("Play sent once, taken", w.log)

    def test_a_pause_or_another_wish_ends_it(self):
        def dead(w): w.off = set(W.ROOMS)
        w = self.run_(change=dead, meanwhile=[(9000, lambda c: c.other())])
        self.assertIn("left, something else was asked for", w.log)
        self.assertLess(w.ended, 30000)
        self.assertEqual(w.orders, 0)

    def test_a_newer_request_keeps_the_older_ones_order_in(self):   # both on their way: one that waited for a call's end, one from the next call
        for at in range(1500, 9000, 500):
            w = self.run_(meanwhile=[(at, lambda c: c.newer())])
            before = w.sent_at is not None and w.sent_at <= at
            self.assertEqual(w.orders, int(before), (at, w.log))
            calls = [a for t, _, a in w.calls if t > at + 4000 and a in ("SetAVTransportURI", "Play")]
            self.assertFalse(not before and calls, (at, calls))      # nor asks a room in, nor plays

    def fails(self, then, change=None, rest=1000, **k):
        """Every speaker is silent till it has failed, then all are back; then(world, c) goes on from there."""
        def dead(w): w.off = set(W.ROOMS)
        def after(w, c):
            w.off = set()
            c.on(500)
            return then(w, c)
        return self.run_(change=dead, rest=rest, after=after, **k)

    NONE, GOING, AGAIN = range(3)

    def test_play_brings_a_failed_request_back(self):
        def then(w, c):
            for r in W.ROOMS:
                w.q[r]["state"] = "STOPPED"
            return c.go_on()
        w = self.fails(then)
        self.assertEqual((w.went, w.orders), (self.AGAIN, 1), w.log[-900:])
        for before in (True, False):                             # old music that played on all the while is what they wanted changed
            def dead(w): w.off, w.before = set(W.ROOMS), before
            w = self.run_(change=dead, rest=1000, after=lambda w, c: (w.off.clear(), c.go_on())[1])
            self.assertEqual(w.orders, int(before), w.log[-900:])

    def test_play_never_brings_back_what_was_paused_stopped_or_replaced(self):
        for how in ("other", "paused"):                          # another wish or a pause by touch; "never mind", or a pause said
            w = self.fails(lambda w, c: (getattr(c, how)(), c.go_on())[1])
            self.assertEqual((w.went, w.orders), (self.NONE, 0), (how, w.log))
            def dead(w): w.off = set(W.ROOMS)
            w = self.run_(change=dead, rest=1000, meanwhile=[(9000, lambda c: getattr(c, how)())], after=lambda w, c: (w.off.clear(), c.go_on())[1])
            self.assertEqual((w.went, w.orders), (self.NONE, 0), (how, "while it was tried", w.log))

    def test_play_too_late_is_what_is_loaded(self):
        w = self.fails(lambda w, c: (c.on(125000), c.go_on())[1])
        self.assertEqual((w.went, w.orders), (self.NONE, 0), w.log)

    def test_play_leaves_music_that_started_meanwhile_alone(self):
        def then(w, c):
            for r in W.ROOMS:
                w.q[r].update(state="PLAYING", songs=9, upd=w.q[r]["upd"] + 5)
            return c.go_on()
        w = self.fails(then)
        self.assertEqual(w.orders, 0, w.log)
        self.assertIn("something else plays by now", w.log)

    def test_it_ends_after_a_minute(self):
        def dead(w): w.off = set(W.ROOMS)
        w = self.run_(change=dead)
        self.assertIn("given up", w.log)
        self.assertTrue(45000 < w.ended < 80000, w.ended)
        self.assertEqual(w.orders, 0)

    def test_no_room_is_asked_in_while_sonos_searches(self):
        for seed in range(12):
            w = self.run_("rooms join late", seed)
            last = max((t for t, _, a in w.calls if a == "SetAVTransportURI" and t < w.sent_at), default=0)
            self.assertGreater(w.sent_at - last, 3500)           # (a join may change the group's number, which the order goes to)


class Rules(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "r.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-I", str(FW), "-o", str(so), *(str(FW / f) for f in ("music_logic.c", "music_ask_logic.c", "sonos_rooms_logic.c")), "-lm"], check=True)
        cls.c = ctypes.CDLL(str(so))
        cls.c.music_press.argtypes = [ctypes.c_bool] * 4 + [ctypes.c_longlong]
        cls.c.sr_no.restype = ctypes.c_bool

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_the_play_button(self):
        PLAY, PAUSE, REQUEST, AGAIN, NOTHING = range(5)
        for shows, going, failed, sent, since, want in (
                (0, 0, 0, 0, 9000, PLAY), (1, 0, 0, 0, 9000, PAUSE), (1, 0, 0, 0, 500, NOTHING), (0, 1, 0, 0, 9000, REQUEST), (0, 1, 1, 0, 100, REQUEST),
                (0, 0, 1, 0, 9000, AGAIN), (0, 0, 0, 1, 300, NOTHING), (1, 0, 0, 1, 9000, NOTHING), (1, 1, 0, 0, 9000, PAUSE)):
            self.assertEqual(self.c.music_press(shows, going, failed, sent, since), want, (shows, going, failed, sent, since))
        m = (FW / "music.c").read_text()
        for f in ("static void play_cb(", "static void mc_btn_cb("):     # every Play button, by the one rule
            self.assertIn("play_pressed(", m[m.index(f):][:1500])

    def test_play_said_in_a_talk_is_what_they_asked_for(self):   # never the old queue: here, in a call through the Mac, and in a talk
        r = lambda f: (FW / f).read_text()                       # noqa: E731
        m, t = r("music.c"), r("live_tools.c")
        f = m[m.index("music_on_t music_ask_go_on(void)\n"):][:700]
        self.assertLess(f.index("if (going)"), f.index("else if (failed && ask_again(number, true))"))
        self.assertIn("#define FAILED_KEPT_MS (2 * 60 * 1000)", m)
        self.assertLess(t.index("music_play_on(a.b, said"), t.index("music_ask_first(a.mac"))    # before the last request's question is forgotten
        self.assertIn('live_tools_go_on(cJSON_GetStringValue(cJSON_GetObjectItem(j, "go_on")))', r("live.c"))
        self.assertEqual(r("talk.c").count('if (music_ask_lately()) esp_http_client_set_header(c, "X-Puffs-Music", "1");'), 2)
        self.assertIn('if (!strcmp(text, "music")) music_ask_go_on();', r("talk.c"))
        b = (FW.parents[1] / "companion/puffs_bridge.py").read_text()
        self.assertIn('go_on=q.get("go_on") == ["1"]', b)
        self.assertIn('self._frame(b"P", b"music")', b)

    def test_a_clear_no(self):
        sys.path.insert(0, str(FW.parents[1] / "companion"))
        import puffs_sonos as ps
        for said, no in (("No.", 1), ("nope", 1), ("no thanks, leave it out", 1), ("don't", 1), ("leave it out", 1), ("keep her room out of it", 1), ("not tonight", 1), ("", 0),
                         ("um, what?", 0), ("yes", 0), ("sure go ahead", 0), ("play something nice", 0), ("I don\u2019t think so", 1), ("I know", 0)):
            self.assertEqual((self.c.sr_no(said.encode()), ps.said_no(said)), (bool(no), bool(no)), said)

    def test_rooms_at_zero(self):
        out = ctypes.create_string_buffer(48)
        for zero, of, names, want in ((0, 5, "", ""), (1, 5, "Den", "Den at 0"), (2, 5, "Den, Loft", "Den, Loft at 0"), (3, 5, "Bunk Room, Cinema, Den", "3 of 5 rooms at 0"),
                                      (5, 5, "x", "Volume is at 0")):
            self.c.ma_zero(out, 48, zero, of, names.encode())
            self.assertEqual(out.value.decode(), want)


if __name__ == "__main__":
    unittest.main()
