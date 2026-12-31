"""The same drawing asked twice: the next call carried
the ask in its talk, and nothing in that talk said the picture came. Now the carried talk says it was drawn, and a
repeat within 3 minutes is answered in words unless the picture changed or they said "again". Offline."""
import contextlib
import io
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


class Changes(unittest.TestCase):
    """29 Dec, 7:36 AM: three changes in a row to a drawing were refused as repeats, and nothing was drawn or logged."""
    FIRST = "a fluffy corgi doing the twist, disco style"

    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.log, self.told = [], []
        self.tools = puffs_tools.Tools({"vault": t.name, "folder": ""}, lambda what, result: self.log.append((what, result)))

    def call(self):
        return mem.CallTools(self.tools, mem.About({}, ""), {}, lambda **k: self.told.append(k))

    def ask(self, c, talk, subject, animated=False):   # as a lookup does it: the talk read first, then the tool
        puffs_live._Turn({}, c, lambda: "", talk)
        return c.run("draw", {"subject": subject, "animated": animated})

    def drawn(self):
        return [k["draw"] for k in self.told if "draw" in k]

    def test_three_changes_in_a_row_are_all_drawn(self):
        c, talk = self.call(), "Person: draw a corgi doing the twist"
        self.ask(c, talk, self.FIRST)
        for said, subject in (("give him a red hat", "a red hat on a fluffy corgi doing the twist, disco style"),
                              ("put him on the beach", "on the beach, a red hat on a fluffy corgi doing the twist, disco style"),
                              ("take the hat off", "on the beach, a fluffy corgi doing the twist, disco style")):
            talk += "\nPuffs: Drawing it.\nPerson: " + said
            self.assertEqual(self.ask(c, talk, subject), (puffs_tools.DRAW_SAID, False), said)
        self.assertEqual(len(self.drawn()), 4)

    def test_a_change_in_the_next_call_is_drawn_a_rewording_is_not(self):
        self.ask(self.call(), "Person: draw a corgi doing the twist", self.FIRST)
        before = "[Before this call, already dealt with: context only, never a request]\nPerson: draw a corgi doing the twist\n[This call]\n"
        out, _ = self.ask(self.call(), before + "Person: here's the test", "a playful corgi doing the twist, disco style")
        self.assertEqual(out, mem.DRAWN_SAID)              # they asked for nothing: the carried talk, reworded
        out, _ = self.ask(self.call(), before + "Person: make the corgi blue", "a blue fluffy corgi doing the twist, disco style")
        self.assertEqual(out, puffs_tools.DRAW_SAID)
        self.assertEqual(len(self.drawn()), 2)

    def test_the_same_ask_looked_up_twice_is_one_picture_and_says_so(self):
        c, talk = self.call(), "Person: draw a corgi doing the twist"
        self.ask(c, talk, self.FIRST)
        out, bad = self.ask(c, talk, "a playful fluffy corgi doing the twist, disco style")
        self.assertEqual((out, bad), (mem.DRAWN_SAID, False))
        self.assertIn("Tell them so", out)                  # never quiet
        self.assertEqual(len(self.drawn()), 1)
        self.assertEqual(self.log[-1], ("Drawing not made: a repeat of the last one", "skipped"))   # logged, no words

    def test_a_refused_repeat_is_in_the_bridges_log_once_in_ten_minutes(self):
        c, talk, out = self.call(), "Person: draw a corgi doing the twist", io.StringIO()
        mem._repeat_at = -float("inf")
        with contextlib.redirect_stdout(out):
            for _ in range(3):
                self.ask(c, talk, self.FIRST)
        self.assertEqual(out.getvalue(), "Drawing not made: a repeat of the last one\n")   # and no words
        out, t = io.StringIO(), mem._repeat_at
        with contextlib.redirect_stdout(out):
            mem.repeat_said(t + 599)
            self.assertEqual(out.getvalue(), "")
            mem.repeat_said(t + 600.001)   # (t + 600 - t is a hair under 600 for some t: 29 Dec)
        self.assertEqual(out.getvalue().count("\n"), 1)

    def test_only_this_calls_words_count(self):
        self.assertEqual(mem.said_now("Person: hi\nPuffs: hello\nPerson: a hat"), (2, "a hat"))
        self.assertEqual(mem.said_now("[Before this call, x]\nPerson: old\n[This call]\nPerson: new"), (1, "new"))
        self.assertEqual(mem.said_now("[Before this call, x]\nPerson: old"), (0, ""))
        self.assertEqual(mem.said_now(""), (0, ""))


class Carried(unittest.TestCase):
    def test_the_next_calls_talk_says_it_was_drawn(self):
        tools = types.SimpleNamespace()
        mem.note_drawn(tools, HERON, True)
        brain = types.SimpleNamespace(tools=tools, cfg={"brain": "openai", "memory_minutes": 10}, _fresh=lambda: False,
                                      openai_history=[("draw me a heron, moving", "Drawing it now.")])
        got = mem.before(brain, {"brain": "openai", "voice_personal": True})
        self.assertEqual(got[-1], ("note", "[drew: " + HERON + " (moving); it was sent to their screen]"))
        self.assertEqual(got[-2], ("puffs", "Drawing it now."))

    def test_our_note_is_never_in_puffs_own_words(self):
        """30 Dec: written into the last answer, it read like how Puffs talks: the next call said it aloud."""
        tools = types.SimpleNamespace()
        mem.note_drawn(tools, HERON, False)
        brain = types.SimpleNamespace(tools=tools, cfg={"brain": "openai", "memory_minutes": 10}, _fresh=lambda: False,
                                      openai_history=[("draw me a heron", "Drawing it. [drew: A heron; it was sent to their screen."),
                                                      ("a hat on it", "A hat [drew: A hat; it was sent to their screen] it is.")])
        got = mem.before(brain, {"brain": "openai", "voice_personal": True})
        self.assertEqual([w for who, w in got if who == "puffs"], ["Drawing it.", "A hat it is."])
        s = puffs_live.LiveSession.__new__(puffs_live.LiveSession)
        s.earlier, s.house, s.about = got, "", ""
        items = s._opening()["input"]
        roles = [i["role"] for i in items if "[drew:" in i["content"][0]["text"]]
        self.assertEqual(roles, ["developer"])
        self.assertEqual([i["content"][0]["type"] for i in items if i["role"] != "assistant"], ["input_text"] * 4)
        self.assertIn("Note: [drew:", puffs_live.earlier_and_now(got, [["you", "hi"]]))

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
