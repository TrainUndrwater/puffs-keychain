"""A whole search for music, start to end: the real sonos_find.c against made-up OpenAI and Sonos servers and a made-up
clock. Nothing leaves this computer. It can't show that the real servers
answer this way, only that Puffs does the right thing for each answer."""
import ctypes
import itertools
import json
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from test_sonos_find import FW, GROUP, TOOLS, answer, tool  # noqa: E402

COUNT = itertools.count()
STARTED, NOT_FOUND, NO_SIGNIN, ENDED, FAILED, UNSURE, IN_CALL, NO_MEMORY, DROPPED, DIDNT = range(10)
HEADERS = ("esp_attr esp_crt_bundle esp_heap_caps esp_http_client esp_timer live live_kit mac_status nvs sonos_direct sync talk use_log "
           "sdkconfig freertos/FreeRTOS freertos/idf_additions freertos/semphr freertos/task").split()
OPENAI, TOKEN = "api.openai.com/v1/responses", "mcp-oauth/token"
RAN = {"output": [{"type": "mcp_call", "approval_request_id": "mcpr_0", "status": "completed", "error": None, "output": "ok"}]}
PASS = {"access_token": "PASS1", "expires_in": 3600, "refresh_token": "turned"}


class Whole(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        d = pathlib.Path(cls.tmp.name)
        for h in HEADERS:
            (d / h).parent.mkdir(exist_ok=True)
            (d / f"{h}.h").write_text('#include "shim.h"\n')
        src = d / "sonos_find.c"                     # copied: its own folder's headers would come before the made-up ones
        src.write_text((FW / "sonos_find.c").read_text())
        cls.so = d / "whole.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-g", "-O1", "-Wall", "-Wextra", "-Werror", "-I", str(d), "-I", str(HERE / "sonos_sim"), "-I", str(FW), "-o",
                        str(cls.so), str(src), str(FW / "sonos_find_logic.c"), str(FW / "music_logic.c"), str(FW / "month_logic.c"), str(HERE / "sonos_sim/sim.c"), "-lm"],
                       check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def setUp(self):
        # each test its own copy, so its own memory
        so = pathlib.Path(self.tmp.name) / f"{next(COUNT)}.so"
        so.write_bytes(self.so.read_bytes())
        self.c = c = ctypes.CDLL(str(so))
        c.sonos_find_later_due.restype = ctypes.c_bool
        c.sonos_find.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
        c.sim_now.restype = ctypes.c_int64
        for f in ("sim_keep", "sim_log", "sim_url", "sim_body", "sonos_find_line"):
            getattr(c, f).restype = ctypes.c_char_p

    def boot(self, keep=b"a1\nclient\nfirst", on=1, told=1):
        self.c.sim_flash(keep is not None, keep or b"", on, told)
        self.c.sonos_find_init()

    def step(self, url, d, status=200, wait=800, piece=1400, piece_ms=5, drop=0):
        raw = d if isinstance(d, bytes) else json.dumps(d, indent=2).encode()
        self.c.sim_step(url.encode(), status, raw, len(raw), wait, piece, piece_ms, drop)

    def find(self, words="relaxing Christmas music", wait=20000):
        t = self.c.sim_now()
        self.c.sim_talk(1)                           # the pass isn't got ahead meanwhile
        r = self.c.sonos_find(words.encode(), GROUP.encode(), wait)
        self.took = self.c.sim_now() - t
        self.c.sim_talk(0)
        self.assertEqual(self.c.sim_blocks(), 0, "memory or a connection wasn't given back")
        self.assertLessEqual(self.took, wait + 100)
        log = self.c.sim_log().decode()
        for private in (words, GROUP, "PASS1", "turned", "first", "KEY", "client"):
            self.assertNotIn(private, log)
        return r

    def seen(self):
        return [(self.c.sim_url(i).decode(), self.c.sim_body(i).decode()) for i in range(self.c.sim_nseen())]

    def test_a_search_from_start_to_end(self):
        self.boot()
        self.step(TOKEN, PASS)
        self.step(OPENAI, answer(), wait=3000)
        self.step(OPENAI, RAN, wait=3000)
        self.assertEqual(self.find(), STARTED)
        (_, form), (_, ask), (_, go) = self.seen()
        self.assertIn("refresh_token=first", form)
        self.assertEqual(json.loads(ask)["tools"][0]["authorization"], "PASS1")
        go = json.loads(go)
        self.assertEqual(go["input"][1:-1], answer()["output"])          # the first answer goes back whole
        self.assertEqual(go["input"][-1]["approval_request_id"], "mcpr_0")
        self.assertEqual(self.c.sim_keep(), b"a1\nclient\nturned")       # the new sign-in is in flash

    def test_each_ask_is_on_the_months_count_once(self):   # 31 Dec: month_logic.h, gpt-6-luna's prices
        use = lambda i, o: {"usage": {"input_tokens": i, "input_tokens_details": {"cached_tokens": 1000}, "output_tokens": o}}  # noqa: E731
        first, second = 9000 / 10 + 10 + 50, 11000 / 10 + 10 + 5
        for a, b, usd in ((use(10000, 100), use(12000, 10), first + second), (use(10000, 100), {}, first + 1700), ({}, {}, 3400)):
            self.setUp()
            self.boot()
            self.step(TOKEN, PASS)
            self.step(OPENAI, dict(answer(), **a))
            self.step(OPENAI, dict(RAN, **b))
            self.assertEqual(self.find(), STARTED)
            self.assertEqual((self.c.sim_asks(), self.c.sim_usd()), (2, usd))   # not Sonos' own pass
        self.setUp()
        self.boot()
        self.step(TOKEN, PASS)
        self.step(OPENAI, {"error": {}}, status=429)
        self.assertEqual((self.find(), self.c.sim_asks()), (FAILED, 0))         # refused: nothing to pay
        self.setUp()
        self.boot()
        self.step(TOKEN, PASS)
        self.c.sim_full(1)
        self.assertEqual((self.find(), self.c.sim_asks(), self.c.sim_nseen()), (FAILED, 0, 1))   # the month's limit: OpenAI isn't asked

    def test_the_last_look_comes_with_nothing_started_and_can_stop_it(self):
        for ok, want, asked in ((False, DROPPED, 2), (True, STARTED, 3)):
            self.setUp()
            self.boot()
            self.step(TOKEN, PASS)
            self.step(OPENAI, answer())
            self.step(OPENAI, RAN)
            seen = []
            gate = ctypes.CFUNCTYPE(ctypes.c_bool)(lambda: seen.append(self.c.sim_nseen()) or ok)
            self.assertEqual(self.c.sonos_find_if(b"jazz", GROUP.encode(), 20000, gate), want)
            self.assertEqual((seen, self.c.sim_nseen(), self.c.sim_blocks()), ([2], asked, 0))

    def test_a_mood_is_said_to_be_no_station_and_searched_once(self):   # 30 Dec: "relaxing piano" came as a station, and a second search took 5 to 7 s
        T = [tool("play_station", "Plays a station."), tool("play_playlist", "Plays a playlist.")]
        station, playlist = answer("play_station", tools=T), answer("play_playlist", tools=T)
        for words, pick, said in (("relaxing piano", playlist, True), ("KEXP", station, True), ("Sunset Fuzz", station, True), ("Radiohead", playlist, True),
                                  ("a piano station", station, False), ("KEXP 90.3 FM", station, False), ("Quiet Radio", station, False)):
            with self.subTest(words):
                self.setUp()
                self.boot()
                self.step(TOKEN, PASS)
                self.step(OPENAI, pick, wait=4000)
                self.step(OPENAI, RAN)
                self.assertEqual(self.find(words), STARTED)     # what it picks goes: a station's own name may be one
                sent = [json.loads(b) for _, b in self.seen()[1:]]
                self.assertEqual(["doesn't say station" in d["instructions"] for d in sent], [said] * 2)   # one search, one go; both with the same words
                self.assertEqual(sent[-1]["input"][1:-1], pick["output"])

    def test_the_silent_test_can_stop_the_order_with_its_connection_open(self):
        for go, want in ((0, DROPPED), (1, STARTED)):
            self.setUp()
            self.boot()
            self.step(TOKEN, PASS)
            self.step(OPENAI, answer())
            self.step(OPENAI, RAN)
            self.c.sim_may_go(go)
            self.assertEqual(self.find(), want)
            self.assertEqual(self.c.sim_asked_to_go(), 1)   # only the order is asked about, not the pass or the search
            self.assertEqual(any("mcpr_0" in b for _, b in self.seen()), bool(go))

    def test_the_pass_is_used_again_until_it_runs_out(self):
        self.boot()
        self.step(TOKEN, PASS)
        for _ in range(2):
            self.step(OPENAI, answer())
            self.step(OPENAI, RAN)
        self.assertEqual([self.find(), self.find()], [STARTED, STARTED])
        self.c.sim_pass(3600 * 1000)
        self.step(TOKEN, {**PASS, "access_token": "PASS2", "refresh_token": "third"})
        self.step(OPENAI, answer())
        self.step(OPENAI, RAN)
        self.assertEqual(self.find(), STARTED)
        self.assertIn("refresh_token=turned", self.seen()[5][1])
        self.assertEqual(self.c.sim_keep(), b"a1\nclient\nthird")

    def test_as_many_tools_as_sonos_has_with_long_descriptions(self):
        self.boot()
        many = [tool(f"t{i}", "Play one thing. " + "A long word about it. " * 60) for i in range(40)] + TOOLS   # ~65 KB
        self.step(TOKEN, PASS)
        self.step(OPENAI, answer(tools=many))
        self.step(OPENAI, RAN)
        self.assertEqual(self.find(), STARTED)

    def test_too_big_an_answer_starts_nothing(self):
        self.boot()
        self.step(TOKEN, PASS)
        self.step(OPENAI, answer(tools=[tool("alpha", "Play " + "x" * 130000)]))
        self.assertEqual(self.find(), FAILED)
        self.assertEqual(self.c.sim_nseen(), 2)

    def test_volume_is_never_approved(self):
        self.boot()
        self.step(TOKEN, PASS)
        self.step(OPENAI, answer("beta"))
        self.assertEqual(self.find(), NOT_FOUND)
        self.assertEqual(self.c.sim_nseen(), 2)                          # no second request at all

    def test_not_found(self):
        self.boot()
        self.step(TOKEN, PASS)
        self.step(OPENAI, answer())
        self.step(OPENAI, {"output": [{**RAN["output"][0], "status": "failed", "error": "no match"}]})
        self.assertEqual(self.find(), DIDNT)             # it was found, and not started

    def test_a_slow_answer_ends_in_time_with_nothing_started(self):
        self.boot()
        self.step(TOKEN, PASS)
        self.step(OPENAI, answer(), wait=60000)
        self.assertEqual(self.find(), FAILED)
        self.assertEqual(self.c.sim_nseen(), 2)

    def test_an_answer_that_only_trickles_in_ends_in_time(self):
        self.boot()
        self.step(TOKEN, PASS)
        self.step(OPENAI, answer(), piece=10, piece_ms=900)
        self.assertEqual(self.find(), FAILED)
        self.assertEqual(self.c.sim_nseen(), 2)

    def test_too_late_to_hear_how_it_went_starts_nothing(self):
        self.boot()
        self.step(TOKEN, PASS)
        self.step(OPENAI, answer(), wait=17500)
        self.assertEqual(self.find(), FAILED)
        self.assertEqual(self.c.sim_nseen(), 2)

    def test_approved_and_then_silence_is_not_said_to_have_failed(self):
        for kind in ({"wait": 60000}, {"drop": 3}, {"status": 500}):
            with self.subTest(kind):
                self.setUp()
                self.boot()
                self.step(TOKEN, PASS)
                self.step(OPENAI, answer())
                self.step(OPENAI, RAN, **kind)
                self.assertEqual(self.find(), UNSURE)

    def test_approval_that_never_left_or_was_refused_started_nothing(self):
        for kind in ({"drop": 1}, {"drop": 2}, {"status": 400}):
            with self.subTest(kind):
                self.setUp()
                self.boot()
                self.step(TOKEN, PASS)
                self.step(OPENAI, answer())
                self.step(OPENAI, RAN, **kind)
                self.assertEqual(self.find(), FAILED)

    def test_no_wifi_and_broken_answers(self):
        for steps in ([(TOKEN, PASS, {"drop": 1})], [(TOKEN, PASS, {"drop": 3})], [(TOKEN, b"<html>", {})], [(TOKEN, PASS, {"status": 503})],
                      [(TOKEN, PASS, {}), (OPENAI, answer(), {"drop": 1})], [(TOKEN, PASS, {}), (OPENAI, answer(), {"drop": 3})],
                      [(TOKEN, PASS, {}), (OPENAI, {"error": {}}, {"status": 429})]):
            with self.subTest(steps[-1][2]):
                self.setUp()
                self.boot()
                for url, d, kind in steps:
                    self.step(url, d, **kind)
                self.assertEqual(self.find(), FAILED)
                self.assertEqual(self.c.sim_left(), 0)

    def test_a_sign_in_sonos_ended_asks_the_mac_for_a_new_one(self):
        self.boot()
        self.step(TOKEN, {"error": "invalid_grant"}, status=400)
        self.assertEqual(self.find(), ENDED)
        self.assertEqual(self.find(), ENDED)                             # and doesn't keep asking Sonos
        self.assertIn(b"again", self.c.sonos_find_line())
        self.step("/sonos/kit?have=a1", {"id": "b2", "client_id": "client", "refresh_token": "fresh"})
        self.c.sonos_find_tick()
        self.assertEqual(self.c.sim_keep(), b"b2\nclient\nfresh")

    def test_tools_sonos_does_not_give_mean_a_new_pass_next_time(self):
        self.boot()
        self.step(TOKEN, PASS)
        self.step(OPENAI, {"output": [{"type": "mcp_list_tools", "tools": [], "error": "401"}]})
        self.assertEqual(self.find(), FAILED)
        self.step(TOKEN, PASS)
        self.step(OPENAI, answer())
        self.step(OPENAI, RAN)
        self.assertEqual(self.find(), STARTED)

    def test_nothing_is_asked_without_a_sign_in_a_key_or_memory(self):
        self.boot(keep=None)
        self.assertEqual(self.find(), NO_SIGNIN)
        for free, piece, key, want in ((140, 1024, 0, NO_MEMORY), (1024, 60, 0, NO_MEMORY), (1024, 1024, 1, FAILED)):
            self.setUp()
            self.boot()
            self.c.sim_set(free, 0, key, 0)
            self.c.sim_piece(piece)
            self.assertEqual(self.find(), want)
            self.assertEqual(self.c.sim_nseen(), 0)

    def test_memory_in_pieces_of_100_kb_is_enough(self):
        self.boot()
        self.c.sim_set(400, 0, 0, 0)
        self.c.sim_piece(100)
        self.step(TOKEN, PASS)
        self.step(OPENAI, answer())
        self.step(OPENAI, RAN)
        self.assertEqual(self.find(), STARTED)

    def test_on_until_they_switch_it_off(self):
        self.c.sonos_find_on.restype = ctypes.c_bool
        for flash, want in ((2, True), (1, True), (0, False)):      # 2: never touched
            self.setUp()
            self.c.sonos_find_on.restype = ctypes.c_bool
            self.boot(on=flash)
            self.assertEqual(self.c.sonos_find_on(), want)

    # ---- beside a call: 10 to 13 KB of internal RAM is all there is as one connects (24 Dec)
    def test_never_a_connection_during_a_call(self):
        self.boot()
        self.c.sim_busy(1)
        self.assertEqual(self.find(), IN_CALL)       # (a connection would not be in the script: it would stop the test)
        self.assertEqual((self.c.sim_nseen(), self.took), (0, 0))

    def test_a_call_that_starts_during_a_search_goes_first(self):
        """Up to the approval; after it the answer is waited for, or nobody knows whether it plays."""
        for at, asked, want in ((400, 1, IN_CALL), (2000, 2, IN_CALL), (6000, 3, STARTED)):
            self.setUp()
            self.boot()
            self.step(TOKEN, PASS)
            self.step(OPENAI, answer(), wait=3000)
            self.step(OPENAI, RAN, wait=3000)
            self.c.sim_call_in(at)
            self.assertEqual(self.find(), want, at)
            self.assertEqual(self.c.sim_nseen(), asked, at)
            self.assertEqual(self.c.sim_keep(), b"a1\nclient\nturned")   # the sign-in is never cut short

    def due(self):
        room, query = ctypes.create_string_buffer(40), ctypes.create_string_buffer(80)
        return (room.value.decode(), query.value.decode()) if self.c.sonos_find_later_due(room, query) else None

    def later(self, words="jazz"):
        self.c.sim_busy(1)
        self.c.sonos_find_later(b"Office", words.encode())

    def test_asked_in_a_call_it_starts_once_after_it(self):
        self.boot()
        self.later("something else")
        self.later("jazz")                           # the latest one counts
        for _ in range(20):
            self.c.sim_pass(30000)                   # ten minutes of talk
            self.assertIsNone(self.due())
        self.c.sim_busy(0)
        self.assertIsNone(self.due())                # the call's memory comes back first
        self.c.sim_pass(1500)
        self.assertEqual(self.due(), ("Office", "jazz"))
        self.assertIsNone(self.due())
        self.assertNotIn("jazz", self.c.sim_log().decode())

    def test_after_a_call_its_memory_is_waited_for(self):
        """Not a fixed time: until it stops coming back and is enough; at last it is tried, to say why on the screen."""
        self.boot()
        self.later()
        self.c.sim_set(38, 0, 0, 0)                  # what a call left of PSRAM (26 Dec)
        self.c.sim_busy(0)
        self.assertIsNone(self.due())
        for free, piece in ((38, 30), (120, 100), (400, 60), (400, 100)):   # too little; growing; in too small pieces; grown
            self.c.sim_pass(1500)
            self.c.sim_set(free, 0, 0, 0)
            self.c.sim_piece(piece)
            if (free, piece) != (400, 100):
                self.assertIsNone(self.due(), (free, piece))
        self.assertEqual(self.due(), ("Office", "jazz"))

    def test_still_growing_is_not_yet_back(self):
        self.boot()
        self.later()
        self.c.sim_set(300, 0, 0, 0)
        self.c.sim_busy(0)
        self.assertIsNone(self.due())
        for free in (400, 500, 600):
            self.c.sim_pass(1500)
            self.c.sim_set(free, 0, 0, 0)
            self.assertIsNone(self.due(), free)
        self.c.sim_pass(500)
        self.assertEqual(self.due(), ("Office", "jazz"))

    def test_memory_that_never_comes_back_is_said(self):
        self.boot()
        self.later()
        self.c.sim_set(60, 0, 0, 0)
        self.c.sim_busy(0)
        for _ in range(19):
            self.assertIsNone(self.due())
            self.c.sim_pass(1000)
        self.c.sim_pass(1500)
        self.assertEqual(self.due(), ("Office", "jazz"))
        self.assertEqual(self.find(), NO_MEMORY)
        self.assertEqual(self.c.sim_nseen(), 0)

    def test_another_call_first_it_goes_on_waiting(self):
        self.boot()
        self.later()
        self.c.sim_busy(0)
        self.due()
        self.c.sim_pass(1000)
        self.c.sim_busy(1)
        self.c.sim_pass(300000)
        self.assertIsNone(self.due())
        self.c.sim_busy(0)
        self.assertIsNone(self.due())
        self.c.sim_pass(1500)
        self.assertEqual(self.due(), ("Office", "jazz"))

    def test_what_waits_can_be_let_go(self):
        for how in ("dropped", "off", "too late"):
            self.setUp()
            self.boot()
            self.later()
            if how == "dropped":
                self.c.sonos_find_later_drop.restype = ctypes.c_bool
                self.assertTrue(self.c.sonos_find_later_drop())
                self.assertFalse(self.c.sonos_find_later_drop())
            if how == "off":
                self.c.sonos_find_set(False)
            self.c.sim_busy(0)
            self.c.sim_talk(how == "too late")
            self.assertIsNone(self.due())
            self.c.sim_pass(121000 if how == "too late" else 1600)
            self.assertIsNone(self.due(), how)
            self.c.sim_talk(0)
            self.assertIsNone(self.due(), how)

    def test_flash_that_fails_is_tried_again_before_the_next_search(self):
        """The new sign-in must reach flash in the end, or the next power cut loses it."""
        self.boot()
        self.c.sim_set(1024, 1, 0, 0)
        self.step(TOKEN, PASS)
        self.step(OPENAI, answer())
        self.step(OPENAI, RAN)
        self.assertEqual(self.find(), STARTED)
        self.assertEqual(self.c.sim_keep(), b"a1\nclient\nfirst")
        self.c.sim_set(1024, 0, 0, 0)
        self.c.sim_pass(5100)
        self.c.sonos_find_tick()
        self.assertEqual(self.c.sim_keep(), b"a1\nclient\nturned")

    # ---- the sign-in from the Mac
    KIT = {"id": "a1", "client_id": "client", "refresh_token": "first"}

    def test_collected_once_and_the_mac_told_only_when_it_is_in_flash(self):
        self.boot(keep=None, told=0)
        self.c.sim_set(1024, 1, 0, 0)                                    # flash fails
        self.step("/sonos/kit?have=", self.KIT)
        self.c.sonos_find_tick()
        self.c.sim_pass(61000)
        self.step("/sonos/kit?have=", self.KIT)                          # so it is asked for again, by no name
        self.c.sonos_find_tick()
        self.assertEqual([u.partition("have=")[2] for u, _ in self.seen()], ["", ""])
        self.c.sim_set(1024, 0, 0, 0)
        self.c.sim_pass(5100)
        self.c.sonos_find_tick()                                         # flash takes it now
        self.assertEqual(self.c.sim_keep(), b"a1\nclient\nfirst")
        self.c.sim_pass(61000)
        self.step("/sonos/kit?have=a1", b"", status=204)
        self.c.sonos_find_tick()
        self.assertEqual([u.partition("have=")[2] for u, _ in self.seen()][-1], "a1")
        self.step(TOKEN, PASS)
        for _ in range(3):
            self.c.sim_pass(61000)
            self.c.sonos_find_tick()                                     # told: only a pass is got ahead, once
        self.assertEqual(self.c.sim_left(), 0)

    def test_a_pass_is_got_ahead_so_a_call_needs_one_connection_less(self):
        self.boot()
        self.c.sim_busy(1)
        self.c.sonos_find_tick()
        self.assertEqual(self.c.sim_nseen(), 0)                          # never during a call
        self.c.sim_busy(0)
        self.step(TOKEN, PASS)
        self.c.sonos_find_tick()
        self.assertEqual(self.c.sim_keep(), b"a1\nclient\nturned")
        self.step(OPENAI, answer())
        self.step(OPENAI, RAN)
        self.assertEqual(self.find(), STARTED)
        self.assertEqual(self.c.sim_nseen(), 3)
        self.assertIn(b"stack left", self.c.sim_log())
        self.assertIn(b"PSRAM largest", self.c.sim_log())

    def test_a_pass_that_can_not_be_got_is_not_asked_for_all_the_time(self):
        self.boot()
        self.step(TOKEN, b"", status=503)
        for _ in range(9):
            self.c.sonos_find_tick()
            self.c.sim_pass(60000)
        self.assertEqual(self.c.sim_nseen(), 1)

    def test_a_connection_the_server_let_go_of_is_made_again(self):
        self.boot()
        self.step(TOKEN, PASS)
        self.step(OPENAI, answer())
        self.step(OPENAI, RAN, drop=4)
        self.assertEqual(self.find(), STARTED)

    # ---- searched for while they still talk (30 Dec: 48 s from the request to the music, 11 of them the search after the talk)
    def in_talk(self, words="jazz", group=GROUP, free=600):
        self.boot()
        self.step(TOKEN, PASS)
        self.c.sonos_find_tick()                     # the pass, got before the talk
        self.c.sim_set(free, 0, 0, 0)
        self.later(words)

    def after(self, words="jazz", group=GROUP, wait=20000):
        self.c.sim_busy(0)
        t = self.c.sim_now()
        r = self.c.sonos_find(words.encode(), group.encode(), wait)
        self.took = self.c.sim_now() - t
        self.c.sonos_find_later_drop()
        self.assertEqual(self.c.sim_blocks(), 0, "memory or a connection wasn't given back")
        log = self.c.sim_log().decode()
        for private in (words, GROUP, "PASS1", "turned", "KEY", "client"):
            self.assertNotIn(private, log)
        return r

    def words(self):
        return [json.loads(b)["input"][0]["content"] for u, b in self.seen() if OPENAI in u]

    def test_searched_in_the_talk_and_only_the_start_waits(self):
        self.in_talk()
        self.step(OPENAI, answer(), wait=6000)
        self.c.sonos_find_early(GROUP.encode())
        self.assertEqual(self.c.sim_nseen(), 2)
        self.assertNotIn("mcp_approval_response", self.seen()[-1][1])    # nothing is started in the talk
        self.c.sonos_find_later(b"Office", b"jazz")                      # asked for again: not looked for again
        self.c.sonos_find_early(GROUP.encode())
        self.c.sim_pass(60000)
        self.assertEqual(self.c.sim_nseen(), 2)
        self.step(OPENAI, RAN, wait=3000)
        self.assertEqual(self.after(), STARTED)
        self.assertLess(self.took, 4000)                                 # and not 6 s more
        go = json.loads(self.seen()[-1][1])
        self.assertEqual(go["input"][1:-1], answer()["output"])          # just as without a talk
        self.assertEqual(go["input"][-1], {"type": "mcp_approval_response", "approve": True, "approval_request_id": "mcpr_0"})
        self.assertEqual(self.words(), ["jazz", "jazz"])

    def test_what_was_said_last_counts(self):
        self.in_talk("piano")
        self.step(OPENAI, answer())
        self.c.sonos_find_early(GROUP.encode())
        self.c.sonos_find_later(b"Office", b"jazz")                      # found already, and then they want something else
        self.step(OPENAI, answer())
        self.step(OPENAI, RAN)
        self.assertEqual(self.after(), STARTED)
        self.assertEqual(self.words(), ["piano", "jazz", "jazz"])

    def test_another_wish_while_it_is_looked_for(self):
        self.in_talk("piano")

        def other():
            self.c.sonos_find_later(b"Office", b"jazz")
            self.c.sonos_find_early(GROUP.encode())
        hook = ctypes.CFUNCTYPE(None)(other)
        self.c.sim_reading(hook)
        self.step(OPENAI, answer())
        self.step(OPENAI, answer())
        self.c.sonos_find_early(GROUP.encode())
        self.step(OPENAI, RAN)
        self.assertEqual(self.after(), STARTED)
        self.assertEqual(self.words(), ["piano", "jazz", "jazz"])        # the older one is never told to start

    def test_a_stop_leaves_nothing_of_it(self):
        for when in ("found", "looked for"):
            with self.subTest(when):
                self.setUp()
                self.in_talk()
                self.step(OPENAI, answer())
                hook = ctypes.CFUNCTYPE(None)(lambda: self.c.sonos_find_later_drop())
                if when != "found":
                    self.c.sim_reading(hook)
                self.c.sonos_find_early(GROUP.encode())
                self.c.sonos_find_later_drop()
                self.assertEqual(self.c.sim_blocks(), 0)
                self.c.sim_busy(0)
                self.c.sim_pass(5000)
                self.assertIsNone(self.due())
                self.assertEqual((self.c.sim_nseen(), self.c.sim_left()), (2, 0))

    def test_another_group_or_too_old_is_searched_for_anew(self):
        for group, old in (("RINCON_7:9", 0), (GROUP, 200000)):
            with self.subTest((group, old)):
                self.setUp()
                self.in_talk()
                self.step(OPENAI, answer(), wait=100)
                self.c.sonos_find_early(GROUP.encode())
                self.c.sim_pass(old)
                self.step(OPENAI, answer(args={"group_id": group, "what": "Christmas jazz"}))
                self.step(OPENAI, RAN)
                self.assertEqual(self.after(group=group), STARTED)
                self.assertEqual(len(self.words()), 3)
                self.assertIn(group, self.seen()[-1][1])

    def test_refused_afterwards_it_is_searched_for_at_once(self):
        self.in_talk()
        self.step(OPENAI, answer())
        self.c.sonos_find_early(GROUP.encode())
        self.step(OPENAI, {"error": 1}, status=400)
        self.step(OPENAI, answer())
        self.step(OPENAI, RAN)
        self.assertEqual(self.after(), STARTED)
        self.setUp()                                                     # no whole answer: it may have started. Never a second one
        self.in_talk()
        self.step(OPENAI, answer())
        self.c.sonos_find_early(GROUP.encode())
        self.step(OPENAI, RAN, drop=3)
        self.assertEqual(self.after(), UNSURE)
        self.assertEqual(self.c.sim_left(), 0)

    def test_never_at_the_talks_cost(self):
        self.in_talk(free=27)                                            # Puffs carries the talk itself: 7 to 11 KB are left then
        self.c.sonos_find_early(GROUP.encode())
        self.c.sonos_find_early(b"")                                     # not grouped that way yet
        self.assertEqual(self.c.sim_nseen(), 1)
        self.assertIn(b"not searched in the talk", self.c.sim_log())
        self.c.sim_set(600, 0, 0, 0)
        self.step(OPENAI, answer())
        hook = ctypes.CFUNCTYPE(None)(lambda: self.c.sim_set(19, 0, 0, 0))   # under the talk's 20 KB meanwhile: given up
        self.c.sim_reading(hook)
        self.c.sonos_find_early(GROUP.encode())
        self.assertEqual(self.c.sim_blocks(), 0)
        self.c.sim_set(600, 0, 0, 0)
        self.step(OPENAI, answer())
        self.step(OPENAI, RAN)
        self.assertEqual(self.after(), STARTED)

    def test_it_can_be_switched_off_and_goes_off_by_itself(self):
        self.in_talk()
        self.c.sonos_find_early_set(0)                                   # from the Mac, without an install
        self.c.sonos_find_early(GROUP.encode())
        self.assertEqual(self.c.sim_nseen(), 1)
        self.c.sonos_find_early_set(1)
        self.step(OPENAI, answer())
        hook = ctypes.CFUNCTYPE(None)(lambda: self.c.sim_set(19, 0, 0, 0))
        self.c.sim_reading(hook)
        self.c.sonos_find_early(GROUP.encode())                          # it took a talk under 20 KB: never again till a restart
        log = self.c.sim_log().decode()
        self.assertRegex(log, r"internal free \d+ B before, 19456 B at the lowest, \d+ B after")
        self.assertIn("no more searching in one until the next restart", log)
        self.c.sim_set(600, 0, 0, 0)
        n = self.c.sim_nseen()
        self.c.sonos_find_later(b"Office", b"piano")
        self.c.sonos_find_early(GROUP.encode())
        self.assertEqual(self.c.sim_nseen(), n)
        nav = (FW / "nav.c").read_text()
        self.assertIn('!strcmp(what, "searchtalk 0")', nav)

    def test_it_is_in_the_build(self):
        m = (FW / "music.c").read_text()
        w = m[m.index("static void voice_wait("):]
        w = w[:w.index("\n}\n")]
        self.assertLess(w.index("sonos_find_later(said, query);"), w.index("sonos_find_early(group);"))
        self.assertLess(w.index("if (for_test())"), w.index("sonos_find_early("))   # the silent test never searches beside a talk

    def test_the_talks_that_were_measured_have_room(self):
        """By way of the Mac (29 Dec): 38 and 48 KB of internal RAM free at the lowest, 23 and 31 in one piece; a search holds 5 at most."""
        src = (FW / "sonos_find.c").read_text()
        kb = {k: int(re.search(rf"#define {k} +\((\d+) \* 1024\)", src)[1]) for k in ("EARLY_INT", "EARLY_BLOCK", "EARLY_LEAST")}
        self.assertEqual(kb, {"EARLY_INT": 28, "EARLY_BLOCK": 12, "EARLY_LEAST": 20})
        for free, piece in ((38, 23), (48, 31)):
            self.assertGreaterEqual(free, kb["EARLY_INT"])
            self.assertGreaterEqual(piece, kb["EARLY_BLOCK"])
            self.assertGreater(free - 5, kb["EARLY_LEAST"])
        for free in (20, 19):                        # right at the floor it goes on, under it not
            self.setUp()
            self.in_talk()
            self.step(OPENAI, answer())
            hook = ctypes.CFUNCTYPE(None)(lambda: self.c.sim_set(free, 0, 0, 0))
            self.c.sim_reading(hook)
            self.c.sonos_find_early(GROUP.encode())
            self.assertEqual(self.c.sim_blocks(), int(free == 20))

    def test_no_pass_no_search_in_the_talk(self):
        self.boot()
        self.later()
        self.c.sonos_find_early(GROUP.encode())
        self.assertEqual(self.c.sim_nseen(), 0)

    def test_switched_off_asks_nobody(self):
        self.boot(keep=None, on=0, told=0)
        for _ in range(5):
            self.c.sim_pass(3600 * 1000)
            self.c.sonos_find_tick()
        self.assertEqual(self.c.sim_nseen(), 0)


if __name__ == "__main__":
    unittest.main()
