"""Music asked for in the same words again starts what they led to before, with no search (30 Dec): the real
wishes_logic.c, and the real music.c and sonos_direct.c in a made-up home (start_world.py). Nothing goes to any speaker."""
import ctypes
import pathlib
import re
import subprocess
import tempfile
import unittest

import start_world as W

FW = W.HERE.parents[1] / "firmware/main"
PLAYS = 5
WORDS = b"quiet piano"
A, B, C, D = (("List " + x, f"x-rincon-cpcontainer:list-{x.lower()}") for x in "ABCD")


class One(ctypes.Structure):
    _fields_ = [("uri", ctypes.c_uint32), ("title", ctypes.c_uint32), ("at", ctypes.c_uint32)]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "w.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-g", "-fsanitize=undefined", "-fno-sanitize-recover=all", "-Wall", "-Wextra", "-Werror", "-I", str(FW), "-o", str(so),
                        str(FW / "wishes_logic.c"), str(FW / "sonos_find_logic.c"), str(FW / "music_logic.c"), "-lm"], check=True)
        cls.c = ctypes.CDLL(str(so))
        cls.c.wi_else.restype = cls.c.wi_write.restype = ctypes.c_bool

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def setUp(self):
        self.a = ctypes.create_string_buffer(8192)
        self.c.wi_read(self.a, b"")

    def pick(self, words, *have):
        return self.c.wi_pick(self.a, words, (ctypes.c_bool * 3)(*have))

    def uris(self, words):
        e = (One * 3)()
        return [x.uri for x in e if x.at] if self.c.wi_known(self.a, words, e) else []

    def test_one_is_searched_for_every_third_time_and_more_every_fourth(self):
        for n, want in ((1, "SDDSDDSDD"), (2, "SDDDSDDDS"), (3, "SDDDSDDDS")):
            self.setUp()
            for i in range(n):
                self.c.wi_note(self.a, 7, 100 + i, 200 + i, True)
            got = "S"
            for _ in range(8):
                i = self.pick(7, True, True, True)
                if i < 0:
                    self.c.wi_note(self.a, 7, 100, 200, True)    # the search found one of them again
                else:
                    self.c.wi_started(self.a, 7, i)
                got += "S" if i < 0 else "D"
            self.assertEqual(got, want)

    def test_the_one_played_longest_ago(self):
        for i in range(3):
            self.c.wi_note(self.a, 7, 100 + i, 200 + i, True)
        got = []
        for _ in range(3):
            i = self.pick(7, True, True, True)
            got.append(i)
            self.c.wi_started(self.a, 7, i)
        self.assertEqual(got, [0, 1, 2])
        self.c.wi_note(self.a, 7, 100, 200, True)
        self.assertEqual(self.pick(7, False, False, True), 2)       # only what Recent still has
        self.assertEqual(self.pick(7, False, False, False), -1)
        self.assertEqual(self.pick(8, True, True, True), -1)        # a new wish

    def test_a_fourth_takes_the_oldest_ones_place_and_a_dropped_one_is_gone(self):
        for i in range(4):
            self.c.wi_note(self.a, 7, 100 + i, 200 + i, True)
        self.assertEqual(sorted(self.uris(7)), [101, 102, 103])
        self.c.wi_drop(self.a, 7, 102, 0)
        self.assertEqual(sorted(self.uris(7)), [101, 103])
        self.c.wi_drop(self.a, 7, 0, 201)                           # by its name too: a list may have two links
        self.c.wi_drop(self.a, 7, 103, 203)
        self.assertEqual(self.uris(7), [])

    def test_fifty_wishes_and_the_unused_ones_go(self):
        for i in range(1, 51):
            self.c.wi_note(self.a, i, i, i, True)
        self.c.wi_started(self.a, 1, 0)
        self.c.wi_note(self.a, 99, 5, 5, True)
        self.assertEqual((self.uris(1), self.uris(2), self.uris(99)), ([1], [], [5]))

    def test_what_is_kept_is_only_numbers_and_survives(self):
        for i in range(1, 51):
            for k in range(3):
                self.c.wi_note(self.a, 0xFFFFFFFF - i, 0xF0000000 + i * 8 + k, 0xF8000000 + i * 8 + k, True)
        out = ctypes.create_string_buffer(int(re.search(r"\d+ \+ WI_MAX \* (\d+)", (FW / "wishes_logic.h").read_text())[1]) * 50 + 24)
        self.assertTrue(self.c.wi_write(self.a, out, len(out)))     # the fullest one fits
        self.assertRegex(out.value.decode(), r"^W1 [0-9a-f]+\n([0-9a-f ]+\n){50}$")
        was, self.a = self.a, ctypes.create_string_buffer(8192)
        self.c.wi_read(self.a, out.value)
        self.assertEqual(self.a.raw, was.raw)
        for bad in (b"", b"W1", b"W2 1\n1 0 1 1 1 0 0 0 0 0 0\n", out.value[:-40], out.value.replace(b" ", b"x"), b"W1 1\n" + b"1 " * 9 + b"\n", b"W1 1\n\n\n"):
            self.c.wi_read(self.a, bad)                             # never a crash, never half a line
            for w in range(1, 51):
                self.assertIn(len(self.uris(0xFFFFFFFF - w)), (0, 3))

    def test_something_else(self):
        for s in ("something else", "a different one", "Something NEW upstairs", "another artist", "play other music", "surprise me"):
            self.assertTrue(self.c.wi_else(s.encode()), s)
        for s in ("relaxing piano", "the newest jazz", "newton", "mother", "elsewhere", "dinner music"):
            self.assertFalse(self.c.wi_else(s.encode()), s)


class Again(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.so = W.build(FW, pathlib.Path(cls.tmp.name))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def home(self, steps, change=None, kind="all is well", seed=1, finds=(A,), recent=(A, B, C, D), said="", rest=130000):
        """The first request, then steps(self's go) one after the other in the same home. -> w; w.went: a row for each request."""
        w = W.world(kind, seed)
        w.stopped = w.nothing = 0
        w.finds, w.recent = list(finds), recent
        for q in w.q.values():
            q["state"] = "STOPPED"
        if change:
            change(w)

        def after(w, c):
            rows = []

            def go(words=WORDS, said="", wait=130000, first=None):
                for q in w.q.values():                              # the last music is over
                    if q["state"] == "PLAYING" and first is None:
                        q["state"] = "STOPPED"
                c.says(said.encode())
                n, s, t = len(w.calls), c.searches(), w.now()
                end = c.start(b"upstairs", words)
                sent = [x for x in w.calls[n:] if x[2] == "SENT"]
                head = next((h for h in W.ROOMS if w.lead[h] == h and w.q[h]["state"] == "PLAYING" and "Attic" in [r for r in W.ROOMS if w.lead[r] == h]), None)
                rows.append(dict(end=end, searched=c.searches() - s, orders=len(sent), what=(w.q[head].get("told") or [None])[0] if head else None, ms=w.now() - t))
                c.on(wait)
                w.catch_up()
                rows[-1]["known"] = c.known(words)
                return rows[-1]
            steps(go, w, c)
            if w.error:
                raise w.error
            return rows
        w.run(self.so, said=said, rest=rest, after=after)
        self.assertIsNone(w.den_at, w.log)                          # the ask-first room never sounds
        self.assertFalse(any(a == "SetAVTransportURI" and r == "Den" for _, r, a in w.calls))
        for x in (*W.ROOMS, "List ", "quiet", "list-"):
            self.assertNotIn(x, w.log)                              # no room, no name, no wish in the log
        return w

    def test_the_second_time_starts_without_a_search(self):
        w = self.home(lambda go, w, c: [go() for _ in range(5)], finds=(A, B, A))
        self.assertEqual([(r["end"], r["searched"], r["orders"], r["what"]) for r in w.went],
                         [(PLAYS, 0, 1, "List A"), (PLAYS, 0, 1, "List A"), (PLAYS, 1, 1, "List B"), (PLAYS, 0, 1, "List A"), (PLAYS, 0, 1, "List B")], w.log)
        self.assertEqual([r["known"] for r in w.went], [1, 1, 2, 2, 2])

    def test_faster(self):
        for seed in range(12):
            w = self.home(lambda go, w, c: go(), seed=seed)
            self.assertEqual((w.went[0]["end"], w.went[0]["searched"], w.went[0]["orders"]), (PLAYS, 0, 1), w.log)

    # ---- a title just as Recent has it (30 Dec: its answer got lost, and a search sent a second order while the first still went in)
    def exact(self, adds, seed, talk=False, stop=False):
        def steps(go, w, c):
            w.adds = list(adds)
            if talk:                                 # in a talk it is sent at once
                c.sim_call(True)
                go(b"Sunset Fuzz", wait=2000)
                c.sim_call(False)
            return go(b"Sunset Fuzz", first=True) if talk else go(b"Sunset Fuzz")
        return self.home(steps, recent=(("Sunset Fuzz", "x-rincon-cpcontainer:sunset"), B), finds=(B,), seed=seed)

    def test_an_exact_title_is_ordered_once(self):
        for seed in range(12):
            for adds, orders, searched, what in (([], 1, 0, "Sunset Fuzz"), (["late"], 1, 0, "Sunset Fuzz"), (["mute"], 2, 1, None)):   # never in: once more
                with self.subTest((seed, adds)):
                    w = self.exact(adds, seed)
                    self.assertEqual([(r["end"], r["orders"], r["searched"]) for r in w.went], [(PLAYS, orders, searched)], w.log)
                    self.assertIn(what, (None, w.went[0]["what"]))

    def test_an_exact_title_sent_in_a_talk_is_not_sent_again_after_it(self):
        for seed in range(12):
            for adds, orders in (([], [1, 1]), (["late"], [1, 0]), (["mute"], [1, 1])):   # (the first: they ask for it once more)
                with self.subTest((seed, adds)):
                    w = self.exact(adds, seed, talk=True)
                    self.assertEqual([r["orders"] for r in w.went], orders, w.log)
                    self.assertEqual((w.went[1]["end"], w.went[1]["searched"], w.went[1]["what"]), (PLAYS, 0, "Sunset Fuzz"), w.log)

    def test_what_recent_has_instead_of_a_search_is_ordered_once(self):   # Sonos' search answers nothing: something like it in Recent goes, watched as well
        for seed in range(12):
            for adds in ([], ["late"]):
                with self.subTest((seed, adds)):
                    def change(w, adds=adds):
                        cloud = w.cloud
                        w.cloud, w.adds = lambda kind, group: -9000 if kind == 0 else cloud(kind, group), list(adds)
                    w = self.home(lambda go, w, c: go(b"the sunset fuzz list"), change, recent=(("Sunset Fuzz", "x-rincon-cpcontainer:sunset"), B), seed=seed)
                    self.assertEqual([(r["end"], r["orders"], r["what"]) for r in w.went], [(PLAYS, 1, "Sunset Fuzz")], w.log)

    def test_something_else_always_searches(self):
        w = self.home(lambda go, w, c: (go(said="play something else, quiet piano"), go(b"something else"), go(b"something else")), finds=(A, B, C, D))
        self.assertEqual([(r["searched"], r["what"]) for r in w.went], [(1, "List B"), (1, "List C"), (1, "List D")])
        self.assertEqual([r["known"] for r in w.went], [2, 0, 0])   # "something else" itself means nothing next time

    def test_stopped_changed_or_replaced_within_two_minutes_is_forgotten(self):
        def stop(w):
            for q in w.q.values():
                if q["state"] == "PLAYING":
                    q["state"] = "PAUSED_PLAYBACK"

        def change(w):
            for q in w.q.values():
                q["told"] = D
        for how in (stop, change):
            for at in (5000, 60000, 95000):
                def steps(go, w, c):
                    w.todo.append((w.now() + 15000 + at, lambda: how(w)))
                    go()
                    go()
                with self.subTest((how.__name__, at)):
                    w = self.home(steps, finds=(A, B))
                    if how is change and at == 5000:                # changed before the first look: that is what plays
                        continue
                    self.assertEqual((w.went[0]["searched"], w.went[0]["known"]), (0, 0), w.log)
                    self.assertEqual((w.went[1]["searched"], w.went[1]["what"]), (1, "List B"), w.log)

    def test_another_wish_within_two_minutes_forgets_the_first(self):
        w = self.home(lambda go, w, c: (go(b"loud jazz"), go()), rest=30000, finds=(A, B, C))
        self.assertEqual([r["searched"] for r in w.went], [1, 1])

    def test_gone_from_recent_is_searched_for(self):
        w = self.home(lambda go, w, c: go(), recent=(B, C), finds=(A, B))
        self.assertEqual((w.went[0]["searched"], w.went[0]["what"], w.went[0]["orders"]), (1, "List B", 1))

    def test_refused_is_searched_for_at_once_and_never_tried_again(self):
        def steps(go, w, c):
            w.adds = ["no"] * 9
            go()
            w.adds = []
            go()
        w = self.home(steps, finds=(A, B, C))
        self.assertEqual([(r["end"], r["searched"], r["orders"], r["what"]) for r in w.went], [(PLAYS, 1, 1, "List B"), (PLAYS, 0, 1, "List B")], w.log)

    def test_no_answer_waits_and_searches_only_once_nothing_was_loaded(self):
        for seed in range(6):
            def steps(go, w, c):
                w.adds = ["mute"]
                go()
            w = self.home(steps, seed=seed, finds=(A, B))
            r = w.went[0]
            self.assertEqual((r["end"], r["searched"], r["orders"], r["what"]), (PLAYS, 1, 2, "List B"), w.log)

    def test_a_list_that_goes_in_late_plays_and_no_second_one_goes_out(self):
        for seed in range(6):
            def steps(go, w, c):
                w.adds = ["late"]
                go()
            w = self.home(steps, seed=seed, finds=(A, B))
            r = w.went[0]
            self.assertEqual((r["end"], r["searched"], r["orders"], r["what"]), (PLAYS, 0, 1, "List A"), w.log)

    def test_bad_wifi_never_gives_two_kinds_of_music(self):
        plays = 0
        for kind in ("lost answers", "weak Wi-Fi", "rooms join late", "slow answers, 0.1 to 5 s", "a room never answers"):
            for seed in range(20):
                keep = {}

                def change(w):                                      # the first one goes well, so there is something to know
                    keep.update({k: getattr(w, k) for k in ("late", "lose", "off", "join_ms", "join_no")})
                    w.late, w.lose, w.off, w.join_ms, w.join_no = (lambda r, a: 50), (lambda r, a: False), set(), {}, {}

                def steps(go, w, c):
                    w.__dict__.update(keep)
                    w.adds = [["", "late", "mute"][seed % 3]]
                    go()
                w = self.home(steps, change, kind, seed, finds=(A, B, C))
                r = w.went[0]
                with self.subTest((kind, seed)):
                    self.assertLessEqual(r["orders"], 2, w.log)
                    if r["orders"] == 2:                            # the second only where the first never went in
                        self.assertEqual(w.adds or seed % 3, 2, w.log)
                    plays += r["end"] == PLAYS
        self.assertGreaterEqual(plays, 80)

    def test_the_silent_test_neither_learns_nor_uses_any(self):
        m = (FW / "music.c").read_text()
        self.assertIn("for_test() ? FIND_NOT_FOUND : wish_go(query, &list)", m)
        self.assertIn("if (!for_test()) wish_new(query);", m)
        self.assertIn("s_try.id || for_test()", m)


if __name__ == "__main__":
    unittest.main()
