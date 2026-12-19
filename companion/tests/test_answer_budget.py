"""Each answer round gets its own 5 s to start (owner, 16 Dec 8:43 AM: "presents for my kids" looked
in the lists and the notes, both quick, and round 2 was cut off at 5.0 s from the question)."""
import sys
import time
import types
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_bridge  # noqa: E402

NS = types.SimpleNamespace


class FakeStream:
    def __init__(self, delay, events, final):
        self.delay, self.events, self.final = delay, events, final
    def __enter__(self):
        return self
    def __exit__(self, *a):
        return False
    def __iter__(self):
        time.sleep(self.delay)
        return iter(self.events)
    def get_final_message(self):
        return self.final


class Tools:
    music_said = None
    def run(self, name, inp):
        return "Nothing found.", False


def tool_round(delay, name="list_read"):   # a quick tool with no "Checking..." line (notes have one since 17 Dec)
    call = NS(type="tool_use", id="t1", name=name, input={"q": "kids"})
    start = NS(type="content_block_start", content_block=NS(type="tool_use", name=name))
    return FakeStream(delay, [start], NS(stop_reason="tool_use", content=[call]))


def answer_round(delay, text):
    ev = [NS(type="content_block_delta", delta=NS(type="text_delta", text=text))]
    return FakeStream(delay, ev, NS(stop_reason="end_turn", content=[NS(type="text", text=text)]))


class AnswerBudget(unittest.TestCase):
    def run_rounds(self, rounds, budget):
        b = puffs_bridge.Brain.__new__(puffs_bridge.Brain)
        b.history, b.tools, b.cfg = [], Tools(), {"api_model": "m"}
        b.ANSWER_BUDGET = budget
        it = iter(rounds)
        client = NS(beta=NS(messages=NS(stream=lambda **k: next(it))))
        t0 = time.time()
        st = {"deadline": t0 + budget, "said": False, "t0": t0}
        return [v for k, v in b._rounds(client, [{"name": "list_read"}], [], st) if k == "say"]

    def test_a_quick_lookup_does_not_eat_the_answers_time(self):
        text = '{"state":"saved","show":"x","done":true,"tone":"neutral","say":"A bike for each of them."}'
        # each round starts within its budget, the two together take longer than one budget
        said = self.run_rounds([tool_round(0.3), answer_round(0.3, text)], budget=0.45)
        self.assertTrue(said, "the answer was cut off")

    def test_a_silent_round_still_gives_up(self):
        with self.assertRaises(puffs_bridge.TookTooLong):
            self.run_rounds([tool_round(0.1), answer_round(1.0, "late")], budget=0.3)


if __name__ == "__main__":
    unittest.main()
