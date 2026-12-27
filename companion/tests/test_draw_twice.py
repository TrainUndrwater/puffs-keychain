"""The same drawing asked twice: the next call carried
the ask in its talk, and nothing in that talk said the picture came. Now the carried talk says it was drawn, and a
repeat within 3 minutes is answered in words unless the picture changed or they said "again". Offline."""
import sys
import tempfile
import time
import types
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_live  # noqa: E402
import puffs_live_memory as mem  # noqa: E402
import puffs_tools  # noqa: E402

HERON = "A goofy cartoon heron in sparkly sunglasses dancing"
HERON2 = "A playful cartoon heron in sparkly sunglasses grooving"


class Guard(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.tools, self.told = puffs_tools.Tools({"vault": t.name, "folder": ""}, lambda what, result: None), []

    def call(self):   # a fresh call: CallTools is made per call, the bridge's tools outlive it
        return mem.CallTools(self.tools, mem.About({}, ""), {}, lambda **k: self.told.append(k))

    def test_the_same_heron_in_the_next_call_is_not_drawn_again(self):
        self.call().run("draw", {"subject": HERON, "animated": True})
        out, bad = self.call().run("draw", {"subject": HERON2, "animated": True})
        self.assertEqual((out, bad), (mem.DRAWN_SAID, False))
        self.assertEqual(len([k for k in self.told if "draw" in k]), 1)          # one picture, one charge

    def test_a_different_picture_moving_or_again_goes_through(self):
        self.call().run("draw", {"subject": HERON, "animated": False})
        self.call().run("draw", {"subject": HERON, "animated": True})             # the still one, now moving
        self.call().run("draw", {"subject": "a snowman skiing downhill", "animated": True})
        c = self.call()
        c.again = True                                                          # "draw it again"
        c.run("draw", {"subject": "a snowman skiing downhill", "animated": True})
        self.assertEqual(len([k for k in self.told if "draw" in k]), 4)

    def test_after_three_minutes_it_draws(self):
        mem.note_drawn(self.tools, HERON, True)
        self.assertTrue(mem.drawn_again(self.tools.drawn, HERON2, True))
        self.assertFalse(mem.drawn_again(self.tools.drawn, HERON2, True, now=time.monotonic() + mem.DRAW_AGAIN_S + 1))

    def test_again_is_read_from_their_latest_words(self):
        c = self.call()
        puffs_live._Turn({}, c, lambda: "", "Person: draw a heron\nPuffs: drawing it\nPerson: draw it again")
        self.assertTrue(c.again)
        puffs_live._Turn({}, c, lambda: "", "Person: draw it again\nPuffs: there\nPerson: nice one")
        self.assertFalse(c.again)


class Carried(unittest.TestCase):
    def test_the_next_calls_talk_says_it_was_drawn(self):
        tools = types.SimpleNamespace()
        mem.note_drawn(tools, HERON, True)
        brain = types.SimpleNamespace(tools=tools, cfg={"brain": "openai", "memory_minutes": 10}, _fresh=lambda: False,
                                      openai_history=[("draw me a heron, moving", "Drawing it now.")])
        got = mem.before(brain, {"brain": "openai", "voice_personal": True})
        self.assertEqual(got[-1][0], "puffs")
        self.assertIn("[drew: " + HERON + " (moving); it was sent to their screen]", got[-1][1])

    def test_nothing_carried_says_nothing(self):
        tools = types.SimpleNamespace()
        mem.note_drawn(tools, HERON, True)
        brain = types.SimpleNamespace(tools=tools, cfg={}, _fresh=lambda: False, openai_history=[])
        self.assertEqual(mem.before(brain, {"brain": "openai", "voice_personal": True}), [])


class EarlierIsContextOnly(unittest.TestCase):
    """The pattern: the second call opened with the first call's heron ask, they
    said only "here's the test", and the draw went out within about a second, from the carried-in ask."""
    def test_the_lookup_sees_earlier_talk_fenced_off(self):
        talk = puffs_live.earlier_and_now([("you", "draw an animated heron"), ("puffs", "Drawing it!")],
                                          [["you", "here's the test"]])
        self.assertTrue(talk.startswith("[Before this call, already dealt with: context only, never a request]\nPerson: draw an animated heron"))
        self.assertTrue(talk.endswith("[This call]\nPerson: here's the test"))
        self.assertEqual(puffs_live.earlier_and_now([], [["you", "hi"]]), "Person: hi")

    def test_the_voice_is_told_so_at_the_start(self):
        src = (Path(__file__).resolve().parents[1] / "puffs_live.py").read_text()
        o = src[src.index("    def _opening(self) -> dict:"):]
        o = o[:o.index("        return ")]
        self.assertIn('"text": EARLIER_DONE}]})', o)
        self.assertIn("never call a tool or start anything because of it", puffs_live.EARLIER_DONE)
        self.assertIn("talk = earlier_and_now(self.earlier, self.turns)", src)


class Paths(unittest.TestCase):
    def test_the_talk_button_notes_its_drawing_too(self):
        src = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()
        self.assertIn("puffs_live_memory.note_drawn(brain.tools, dr", src)


if __name__ == "__main__":
    unittest.main()
