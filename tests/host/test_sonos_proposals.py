"""tools/sonos_proposals.py asks what would play and can't make anything play. No network here."""
import json
import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "tests" / "host")]
import sonos_proposals as sp  # noqa: E402
from test_sonos_find import TOOLS, answer  # noqa: E402

QUIET = lambda *a: None  # noqa: E731


class Proposals(unittest.TestCase):
    def ask(self, reply, asks=(("genre", "jazz"),), status=200):
        self.sent = []

        def post(body, key):
            self.sent.append(body)
            return status, json.dumps(reply).encode()
        return sp.run("KEY", "PASS", post, asks, QUIET)

    def reply(self, name="alpha", **more):
        return {**answer(name, {"group_id": sp.GROUP, "what": "jazz"}), "usage": {"input_tokens": 9000, "output_tokens": 40}, **more}

    def test_it_reports_what_puffs_would_say(self):
        r = self.ask(self.reply())[0]
        self.assertEqual((r["check"], r["proposed"][0]["name"], r["tools"]), ("ok", "alpha", len(TOOLS)))
        self.assertEqual(self.ask(self.reply("beta"))[0]["check"], "refused")
        self.assertAlmostEqual(r["usd"], 0.00092)
        self.assertNotIn("PASS", json.dumps(r))

    def test_nothing_else_can_be_sent(self):
        self.ask(self.reply())
        good = json.loads(self.sent[0])
        sp.only_asks(self.sent[0])
        never = [{**good, "tools": [{**good["tools"][0], "require_approval": "never"}]}, {**good, "previous_response_id": "x"},
                 {**good, "store": True}, {**good, "input": good["input"] + [{"type": "mcp_approval_response", "approve": True}]},
                 {**good, "input": [{"type": "mcp_approval_response", "approve": True, "approval_request_id": "x"}]}, {**good, "tools": []}]
        for d in never:
            with self.assertRaises(sp.Stop):
                sp.send(json.dumps(d).encode(), "KEY")          # refused before the network
        self.assertNotIn("sf_go_body", (ROOT / "tools/sonos_proposals.py").read_text())

    def test_it_stops_if_anything_ran_or_the_money_is_used(self):
        r = self.reply()
        r["output"].append({"type": "mcp_call", "name": "alpha"})
        with self.assertRaises(sp.Stop):
            self.ask(r)
        dear = self.reply(usage={"input_tokens": 1_000_000, "output_tokens": 0})
        self.assertEqual(len(self.ask(dear, sp.ASKS)), 3)        # $0.10 each: a fourth could pass $0.25
        self.assertEqual(len(self.ask({"error": {"message": "bad PASS"}}, sp.ASKS, 401)), 1)


if __name__ == "__main__":
    unittest.main()
