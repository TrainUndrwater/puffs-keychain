"""A whole search for music, start to end: the real sonos_find.c against made-up OpenAI and Sonos servers and a made-up
clock. Nothing leaves this computer. It can't show that the real servers
answer this way, only that Puffs does the right thing for each answer."""
import ctypes
import itertools
import json
import pathlib
import subprocess
import sys
import tempfile
import unittest

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from test_sonos_find import FW, GROUP, TOOLS, answer, tool  # noqa: E402

COUNT = itertools.count()
STARTED, NOT_FOUND, NO_SIGNIN, ENDED, FAILED, UNSURE = range(6)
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
                        str(cls.so), str(src), str(FW / "sonos_find_logic.c"), str(FW / "music_logic.c"), str(HERE / "sonos_sim/sim.c"), "-lm"],
                       check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def setUp(self):
        # each test its own copy, so its own memory
        so = pathlib.Path(self.tmp.name) / f"{next(COUNT)}.so"
        so.write_bytes(self.so.read_bytes())
        self.c = c = ctypes.CDLL(str(so))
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
        r = self.c.sonos_find(words.encode(), GROUP.encode(), wait)
        self.took = self.c.sim_now() - t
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
        self.assertEqual(self.find(), NOT_FOUND)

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
        for free, key in ((150, 0), (1024, 1)):
            self.setUp()
            self.boot()
            self.c.sim_set(free, 0, key, 0)
            self.assertEqual(self.find(), FAILED)
            self.assertEqual(self.c.sim_nseen(), 0)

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
        self.c.sim_pass(61000)
        self.c.sonos_find_tick()                                         # told: nothing more is asked
        self.assertEqual(self.c.sim_left(), 0)
        self.assertEqual([u.partition("have=")[2] for u, _ in self.seen()][-1], "a1")

    def test_switched_off_asks_nobody(self):
        self.boot(keep=None, on=0, told=0)
        for _ in range(5):
            self.c.sim_pass(3600 * 1000)
            self.c.sonos_find_tick()
        self.assertEqual(self.c.sim_nseen(), 0)


if __name__ == "__main__":
    unittest.main()
