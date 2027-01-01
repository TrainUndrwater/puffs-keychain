"""Switching who answers, Claude or GPT (21 Dec 2026). No live calls."""
import json, stat, sys, tempfile, unittest
from pathlib import Path
from unittest.mock import patch
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_bridge
import puffs_model_switch as ms
import puffs_sync


class Words(unittest.TestCase):
    def test_asks_to_switch(self):
        for said in ("Switch to ChatGPT.", "switch to chat GPT", "Use OpenAI", "Can you switch to GPT, please?",
                     "Hey Puffs, talk to ChatGPT now", "Let's try Chat GPT.", "Switch to OpenAI", "switch to Open AI."):
            self.assertEqual(ms.wanted(said), "openai", said)
        for said in ("Switch back to Claude.", "Go back to Claude", "use Cloud", "Switch to Claude, please.",
                     "Okay, change to Claude", "Switch to Anthropic.", "Go back to Mac + Anthropic", "use Mac and Anthropic"):
            self.assertEqual(ms.wanted(said), "api", said)
        for said in ("Which model are you using?", "What AI is this?", "what model am I talking to right now?"):
            self.assertEqual(ms.wanted(said), "which", said)

    def test_normal_asks_are_left_alone(self):
        for said in ("Talk to Claude about dinner", "What is ChatGPT?", "Use the cloud drive for my photos",
                     "Switch to the kitchen speaker", "Is ChatGPT better than Claude?", "Don't switch to ChatGPT",
                     "Tell me about OpenAI", "Will it be cloudy?", "What model is my car?", "Try again", ""):
            self.assertIsNone(ms.wanted(said), said)


class Switching(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name) / "puffs" / "brain.json"
        self.ready = True
        self.cfg = {**puffs_bridge.BRIDGE_DEFAULTS, "vault": tmp.name}
        self.brain = puffs_bridge.Brain(self.cfg)
        self.s = self.make(self.cfg, self.brain)

    def make(self, cfg, brain):
        return ms.ModelSwitch(cfg, brain, {"openai": lambda: self.ready}, self.path, log=lambda *_: None)

    def test_claude_until_told_otherwise(self):
        self.assertEqual(self.s.state(), {"now": "claude", "gpt_ready": True})
        self.assertFalse(self.path.exists())

    def test_there_and_back(self):
        self.assertEqual(self.s.said("Switch to ChatGPT"), "Okay, you're talking with OpenAI now.")
        self.assertEqual((self.cfg["provider"], self.cfg["brain"], self.s.state()["now"]), ("gpt", "api", "gpt"))
        self.assertEqual(self.s.said("Which model are you using?"), "You're talking with OpenAI.")
        self.assertEqual(self.s.said("Go back to Claude"), "Okay, you're talking with Anthropic now.")
        self.assertEqual(self.cfg["provider"], "claude")

    def test_kept_over_a_restart_in_a_private_file(self):
        self.s.choose("openai")
        self.assertEqual(stat.S_IMODE(self.path.stat().st_mode), 0o600)
        cfg = {**puffs_bridge.BRIDGE_DEFAULTS}
        self.make(cfg, puffs_bridge.Brain(cfg))
        self.assertEqual(cfg["provider"], "gpt")

    def test_not_ready_stays_put(self):
        self.ready = False
        self.assertIn("isn't set up", self.s.said("Switch to ChatGPT"))
        self.assertEqual(self.s.current, "api")
        self.assertFalse(self.path.exists())

    def test_the_talk_goes_along_as_words_without_the_lookups(self):
        self.brain.history = [
            {"role": "user", "content": "Any mail?"},
            {"role": "assistant", "content": [{"type": "tool_use", "id": "t", "name": "mail_search", "input": {}}]},
            {"role": "user", "content": [{"type": "tool_result", "tool_use_id": "t", "content": "SECRET MAIL"}]},
            {"role": "assistant", "content": [{"type": "text", "text": "One from Sam."}]},
            {"role": "user", "content": "never answered"}]
        self.brain.timed_out = ("old", 9e9)
        self.s.choose("openai")
        self.assertEqual(self.brain.history, [{"role": "user", "content": "Any mail?"},
                                              {"role": "assistant", "content": [{"type": "text", "text": "One from Sam."}]}])
        self.assertIsNone(self.brain.timed_out)

    def test_a_bad_file_or_another_kind_of_bridge_changes_nothing(self):
        self.path.parent.mkdir(parents=True)
        for bad in ("{", "[]", json.dumps({"brain": "claude-code"}), json.dumps({"brain": ["api"]})):
            self.path.write_text(bad)
            cfg = {"brain": "api"}
            self.make(cfg, self.brain)
            self.assertEqual((cfg["brain"], cfg.get("provider")), ("api", None), bad)
        self.path.write_text(json.dumps({"brain": "openai"}))
        cfg = {"brain": "claude-code"}
        s = self.make(cfg, self.brain)
        self.assertEqual(cfg, {"brain": "claude-code"})
        self.assertIn("can't switch", s.choose("openai"))


class Wired(unittest.TestCase):
    """The bridge itself: a spoken "switch to ChatGPT" is answered on the Mac, and the next ask goes there."""

    def test_spoken_switch_end_to_end(self):
        from tests.test_bridge import BridgeTest
        t = BridgeTest("test_ask")
        t.setUp()
        self.addCleanup(t.tearDown)
        t.cfg["brain"] = "api"
        brain = puffs_bridge.Brain(t.cfg)
        brain.switch = ms.ModelSwitch(t.cfg, brain, {"openai": lambda: True},
                                      Path(t.tmp.name) / "brain.json", log=lambda *_: None)
        t.srv.RequestHandlerClass = puffs_bridge.make_handler(t.cfg, brain)

        def ask(words):
            with patch.object(puffs_sync, "transcribe_final", return_value=words), \
                 patch.object(brain, "_api_stream", side_effect=lambda q: iter([("say", "From " + t.cfg.get("provider", "claude"))])):
                status, body = t.ask()
            self.assertEqual(status, 200)
            return " ".join(v.decode().split("\t", 1)[1] for k, v in t.frames(body) if k == b"W")
        self.assertIn("From claude", ask("What is two plus two?"))
        self.assertIn("talking with OpenAI now", ask("Switch to ChatGPT."))
        self.assertIn("From gpt", ask("What is two plus two?"))
        self.assertIn("talking with Anthropic now", ask("Go back to Claude."))
        self.assertIn("From claude", ask("What is two plus two?"))

    def test_the_mac_app_and_the_keychain_use_the_same_switch(self):
        from tests.test_bridge import BridgeTest
        import http.client
        t = BridgeTest("test_ask")
        t.setUp()
        self.addCleanup(t.tearDown)
        t.cfg["brain"] = "api"
        brain = puffs_bridge.Brain(t.cfg)
        ready = [False]
        brain.switch = ms.ModelSwitch(t.cfg, brain, {"openai": lambda: ready[0]}, Path(t.tmp.name) / "b.json", log=lambda *_: None)
        t.srv.RequestHandlerClass = puffs_bridge.make_handler(t.cfg, brain)
        brain.switch.on_puffs.old = True        # a Puffs that doesn't say its choice: the bridge alone switches, as before

        def req(method, path, token=t.cfg["token"]):
            c = http.client.HTTPConnection("127.0.0.1", t.srv.server_port, timeout=8)
            c.request(method, path, body=b"" if method == "POST" else None, headers={"X-Puffs-Token": token})
            r = c.getresponse()
            got = r.status, r.read()
            c.close()
            return got
        self.assertEqual(req("POST", "/model?use=gpt", "wrong")[0], 401)
        self.assertEqual(req("POST", "/model?use=else")[0], 400)
        code, body = req("POST", "/model?use=gpt")
        self.assertEqual((code, json.loads(body)["now"]), (200, "claude"))        # not set up: it stays, and says so
        self.assertIn("isn't set up", json.loads(body)["say"])
        self.assertEqual(json.loads(req("GET", "/status")[1])["model"], "claude")
        ready[0] = True
        self.assertEqual(json.loads(req("POST", "/model?use=gpt")[1])["now"], "gpt")
        self.assertEqual(json.loads(req("GET", "/status")[1])["model"], "gpt")
        self.assertEqual(json.loads(req("GET", "/health")[1])["model"], {"now": "gpt", "gpt_ready": True})

    def test_runs_on_goes_to_puffs_and_shows_what_puffs_has(self):
        from tests.test_bridge import BridgeTest
        import http.client
        t = BridgeTest("test_ask")
        t.setUp()
        self.addCleanup(t.tearDown)
        t.cfg["brain"] = "api"
        brain = puffs_bridge.Brain(t.cfg)
        ready = [True]
        sw = brain.switch = ms.ModelSwitch(t.cfg, brain, {"openai": lambda: ready[0]}, Path(t.tmp.name) / "b.json", log=lambda *_: None)
        now = [1000.0]
        sw.on_puffs.clock = lambda: now[0]
        plain = puffs_bridge.make_handler(t.cfg, brain)

        class Both(plain):                       # "X-Test-Puffs": as a signed request of Puffs' own
            def _authorized(self):
                self._session = object() if self.headers.get("X-Test-Puffs") else None
                return super()._authorized()
        t.srv.RequestHandlerClass = Both

        def req(method, path, puffs=False):
            c = http.client.HTTPConnection("127.0.0.1", t.srv.server_port, timeout=8)
            c.request(method, path, body=b"" if method == "POST" else None,
                      headers={"X-Puffs-Token": t.cfg["token"], **({"X-Test-Puffs": "1"} if puffs else {})})
            got = json.loads(c.getresponse().read())
            c.close()
            return got
        shown = lambda: {k: v for k, v in req("GET", "/health")["model"].items() if k != "gpt_ready"}
        away = {"now": "claude", "off": True, "note": "Puffs can't be reached right now."}
        self.assertEqual(shown(), away)                                       # not heard since the bridge started
        got = req("POST", "/model?use=gpt")
        self.assertEqual((got["now"], got["say"]), ("claude", "Puffs can't be reached right now, so nothing changed."))
        self.assertNotIn("pick", req("GET", "/status?ai=claude", True))        # Puffs checks in: nothing was kept for it
        self.assertEqual(shown(), {"now": "claude"})
        with patch.object(puffs_bridge.puffs_ble, "nudge") as nudge:
            self.assertEqual({k: v for k, v in req("POST", "/model?use=gpt").items() if k in ("now", "say", "sending")},
                             {"now": "gpt", "say": "", "sending": "gpt"})
            nudge.assert_called_once_with("check")
        self.assertEqual(shown(), {"now": "claude", "sending": "gpt", "note": "Sending to Puffs\u2026"})   # until Puffs says so
        self.assertEqual(t.cfg.get("provider", "claude"), "claude")           # the bridge waits for Puffs too
        req("GET", "/status")                                                 # one of the Mac's own tools: not Puffs
        pick = req("GET", "/status?ai=claude", True)["pick"]
        self.assertEqual(pick["use"], "gpt")
        self.assertEqual(req("GET", "/status?ai=claude", True)["pick"], pick)  # the answer was lost: the same one again
        self.assertEqual(req("POST", "/model?use=gpt", True)["now"], "gpt")   # Puffs took it, and hands it over
        self.assertNotIn("pick", req("GET", f"/status?ai=gpt&pick={pick['id']}", True))
        self.assertEqual(shown(), {"now": "gpt"})
        req("POST", "/model?use=claude")                                      # taken, but changed on Puffs since: that stays
        pick2 = req("GET", "/status?ai=gpt", True)["pick"]
        self.assertGreater(pick2["id"], pick["id"])
        self.assertNotIn("pick", req("GET", f"/status?ai=gpt&pick={pick2['id']}", True))
        self.assertEqual(shown(), {"now": "gpt"})
        req("POST", "/model?use=claude")                                      # Puffs goes away with one on its way
        now[0] += ms.REACH_S + 1
        self.assertEqual(shown(), {**away, "now": "gpt"})
        self.assertNotIn("pick", req("GET", "/status?ai=gpt", True))          # back later: an old pick isn't sprung on it
        self.assertEqual(shown(), {"now": "gpt", "note": "Puffs didn't answer, so nothing changed."})
        now[0] += 61
        self.assertEqual(shown(), {"now": "gpt"})
        req("POST", "/model?use=claude", True)
        ready[0] = False
        self.assertIn("isn't set up", req("POST", "/model?use=gpt")["say"])
        self.assertIsNone(sw.on_puffs.offer())
        ready[0] = True
        req("GET", "/status?wait=0&v=ab", True)                               # an older Puffs: as before
        self.assertEqual(req("POST", "/model?use=gpt")["now"], "gpt")
        self.assertEqual((t.cfg["provider"], shown()), ("gpt", {"now": "gpt"}))

    def test_started_with_the_bridge_and_shown_in_health(self):
        text = (Path(puffs_bridge.__file__)).read_text()
        self.assertIn("puffs_model_switch.ModelSwitch(", text)
        self.assertEqual(puffs_bridge.features({"brain": "openai", "tools": True})["brain"], "openai")


if __name__ == "__main__":
    unittest.main()
