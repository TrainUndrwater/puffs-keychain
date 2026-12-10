"""A timed-out ask stays in the history, and "yes" / "try again" retries it (10 Dec)."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_bridge  # noqa: E402


class RetryTest(unittest.TestCase):
    def brain(self):
        b = puffs_bridge.Brain.__new__(puffs_bridge.Brain)
        b.history = []
        self.asked = []

        def turn(client, text, slow=[True]):
            self.asked.append(text)
            if slow[0]:
                slow[0] = False
                b.history.append({"role": "assistant", "content": [{"type": "tool_use", "id": "t1"}]})
                raise puffs_bridge.TookTooLong("16.0s (tool mail_read)")
            yield "say", "Two new emails."
        b._api_turn = turn
        return b

    def run_ask(self, b, text):
        import types
        sys.modules.setdefault("anthropic", types.SimpleNamespace(Anthropic=lambda **k: None))
        return [v for k, v in b._api_stream(text) if k == "say"]

    def test_timeout_then_yes_retries_the_same_request(self):
        b = self.brain()
        self.assertEqual(self.run_ask(b, "Any new email today?"), ["Sorry, that took too long. Try again?"])
        # the question and the timeout are kept; the half-done tool call is not
        self.assertEqual([m["role"] for m in b.history], ["user", "assistant"])
        self.assertEqual(b.history[0]["content"], "Any new email today?")
        self.assertIn("took too long", b.history[1]["content"][0]["text"])
        self.assertEqual(self.run_ask(b, "Yes, try again."), ["Two new emails."])
        self.assertIn("Any new email today?", self.asked[-1])

    def test_a_new_question_after_a_timeout_is_not_a_retry(self):
        b = self.brain()
        self.run_ask(b, "Any new email today?")
        self.run_ask(b, "What's the weather tomorrow?")
        self.assertEqual(self.asked[-1], "What's the weather tomorrow?")


if __name__ == "__main__":
    unittest.main()
