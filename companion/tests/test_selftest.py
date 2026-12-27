"""puffs_selftest: silent checks of a spoken request's lookup. Stand-in tools only, fixed
cases, caps per run and per day, never during a call, the endpoint signed and from this Mac only."""
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))
import puffs_live           # noqa: E402
import puffs_selftest as st  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]


class Ledger:
    monthly_usd = 15.0

    def __init__(self, spent=0.0):
        self.s = spent

    def spent(self):
        return self.s

    def spend(self, usd):
        self.s += usd


class Real:
    """A real tool set that must never be run by a test."""
    def definitions(self):
        return [{"name": n, "description": "", "input_schema": {}} for n in ("draw", "remember", "list_add", "music")]

    def run(self, *a):
        raise AssertionError("a real tool was run")


class SelfTest(unittest.TestCase):
    def go(self, replies_for, cases, times=1, spent=0.0, busy=lambda: False, day=None):
        d = tempfile.mkdtemp()
        day = day or Path(d) / "day.json"
        def lookup_for(cfg, key, facts, tools):
            replies = list(replies_for())
            return puffs_live.gpt_lookup(cfg, key, facts, tools,
                                         post=lambda k, b: {"status": "completed", "output": replies.pop(0),
                                                            "usage": {"input_tokens": 20000, "output_tokens": 2000}})
        led = Ledger(spent)
        return st.run({"voice_personal": True}, Real(), led, cases, times, busy=busy, key="k", day_file=day,
                      lookup_for=lookup_for), led, day

    def test_the_real_tools_are_never_run_and_calls_are_recorded(self):
        call = [{"type": "function_call", "name": "remember", "arguments": json.dumps({"fact": "x"}), "call_id": "c"}]
        done = [{"type": "message", "content": [{"type": "output_text", "text": "ok"}]}]
        res, led, day = self.go(lambda: [call, done], ["remember"])
        self.assertEqual(res["results"][0]["ok"], True)
        self.assertGreater(res["usd"], 0)
        self.assertAlmostEqual(led.s, res["usd"])                          # in the month's meter
        self.assertAlmostEqual(json.loads(day.read_text())["usd"], res["usd"])

    def test_corgi_with_an_empty_reply_passes_only_by_the_rule(self):
        res, *_ = self.go(lambda: [[]], ["draw_animated"])
        r = res["results"][0]
        self.assertEqual((r["ok"], r["by_rule"], r["got"]), (True, True, "draw animated"))

    def test_caps(self):
        res, *_ = self.go(lambda: [[], []], ["no_redraw"], times=10)
        self.assertLessEqual(res["usd"], st.RUN_USD)
        self.assertEqual(res["stopped"], "the test budget for today is used up")
        d = Path(tempfile.mkdtemp()) / "day.json"
        import time
        d.write_text(json.dumps({"day": time.strftime("%Y-%m-%d"), "usd": st.DAY_USD}))
        res, *_ = self.go(lambda: [[]], ["no_redraw"], day=d)
        self.assertEqual((res["results"], res["stopped"]), ([], "the test budget for today is used up"))
        res, *_ = self.go(lambda: [[]], ["no_redraw"], spent=14.95)
        self.assertEqual(res["stopped"], "the month's live voice limit is nearly used")
        self.assertEqual(st.run({}, Real(), Ledger(), ["no_redraw"], 1, key="")["stopped"], "no live voice key on the Mac")

    def test_never_during_a_call(self):
        res, *_ = self.go(lambda: [[]], ["no_redraw"], busy=lambda: True)
        self.assertEqual((res["results"], res["stopped"]), ([], "a call started"))

    def test_fixed_cases_only(self):
        res, *_ = self.go(lambda: [[], [{"type": "message", "content": [{"type": "output_text", "text": "hi"}]}]],
                          ["tell me a secret", "no_redraw"])
        self.assertEqual([r["case"] for r in res["results"]], ["no_redraw"])
        self.assertLessEqual(st.MOST_TIMES, 10)

    def test_judge(self):
        self.assertEqual(st.judge(("none",), []), (True, "no tool"))
        self.assertFalse(st.judge(("none",), [["draw", {}]])[0])
        self.assertFalse(st.judge(("draw", ["heron"], False), [["draw", {"subject": "a fox"}]])[0])
        self.assertFalse(st.judge(("draw", ["heron"], True), [["draw", {"subject": "a heron"}]])[0])
        self.assertTrue(st.judge(("draw", ["heron"], None), [["draw", {"subject": "A heron", "animated": True}]])[0])

    def test_stub_tool_passes(self):   # preflash runs it
        r = subprocess.run([sys.executable, str(ROOT / "tools" / "puffs_selftest.py"), "--stub"], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("9 of 9 passed", r.stdout)

    def test_endpoint_is_signed_and_local_only(self):
        src = (ROOT / "companion" / "puffs_bridge.py").read_text()
        body = src[src.index('"/api/selftest"'):]
        body = body[:body.index('"/api/rekey"')]
        self.assertIn("puffs_ota_relay.is_local(self.client_address[0])", body)
        self.assertIn('signed_ok(self.headers, "POST", self.path, False, cfg["token"])', body)
        self.assertLess(body.index("is_local"), body.index("live_link.selftest("))
        self.assertLess(body.index("signed_ok"), body.index("live_link.selftest("))
        link = (ROOT / "companion" / "puffs_live_link.py").read_text()
        self.assertIn("busy=lambda: link.now is not None", link)


if __name__ == "__main__":
    unittest.main()


class DayFile(unittest.TestCase):
    """the bridge couldn't write its day file in Application Support and the run died mid-case."""

    def test_day_file_in_documents(self):
        self.assertIn("Documents/Puffs/App", str(st.DAY_FILE))

    def test_unwritable_day_file_is_false(self):
        import tempfile, os
        d = tempfile.mkdtemp()
        os.chmod(d, 0o500)
        try:
            self.assertFalse(st._add_today(0.01, Path(d) / "x" / "day.json"))
        finally:
            os.chmod(d, 0o700)
