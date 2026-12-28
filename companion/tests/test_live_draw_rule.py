""""Draw me an animated version of a Corgi doing the twist" got a completed lookup with no tool and
no words: Puffs said "Got it, drawing that now", then "I couldn't find that." A plain ask to draw draws by rule when
the lookup called no tool; no tool and no words is asked once more, then said honestly; never "couldn't find that"."""
import json
import os
import sys
import types
import unittest
from unittest.mock import patch

sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))
import puffs_live as live          # noqa: E402
import puffs_live_memory as mem    # noqa: E402

ns = types.SimpleNamespace


class DrawAsk(unittest.TestCase):
    def test_plain_asks(self):
        cases = {
            "Draw me an animated version of a Corgi doing the twist": ("a Corgi doing the twist", True),
            "draw a heron": ("a heron", False),
            "Can you draw me a picture of a cat on a skateboard?": ("a cat on a skateboard", False),
            "Puffs, please sketch a lighthouse at night": ("a lighthouse at night", False),
            "Animate a dancing penguin": ("a dancing penguin", True),
            "Make me a picture of a dragon eating pizza": ("a dragon eating pizza", False),
            "make an animation of a bouncing ball please": ("a bouncing ball", True),
            "Paint a sunset over the sea for me": ("a sunset over the sea", False),
            "I want you to draw a moving picture of a rocket": ("a rocket", True),
            "Hey Puffs, could you please draw a snowman": ("a snowman", False),
        }
        for said, want in cases.items():
            with self.subTest(said):
                self.assertEqual(live.draw_ask(f"Person: {said}\nPuffs: Got it, drawing that now."), want)

    def test_not_asks(self):
        for said in ("I drew a cat today", "Did you draw the heron?", "Don't draw anything", "Here's the test",
                     "What did you draw?", "draw it", "draw that", "Can you draw?", "drawing is fun", "the drawer is stuck",
                     "Do not draw a heron", "never draw again", "who drew this", "I like to paint",
                     "Draw it again, but flying", "draw that one again", "draw another one", "draw something"):
            with self.subTest(said):
                self.assertIsNone(live.draw_ask(f"Person: {said}"))

    def test_only_this_call(self):
        before = "[Before this call, already dealt with: context only, never a request]\nPerson: draw a heron\nPuffs: Done.\n"
        self.assertIsNone(live.draw_ask(before + "[This call]\nPerson: hello there\nPuffs: Hi!"))
        self.assertIsNone(live.draw_ask(before + "[This call]\n"))
        self.assertEqual(live.draw_ask(before + "[This call]\nPerson: draw a fox"), ("a fox", False))
        talk = live.earlier_and_now([["you", "draw a heron"], ["puffs", "Done."]], [["you", "thanks"]])
        self.assertIsNone(live.draw_ask(talk))

    def test_the_latest_person_line_counts(self):
        self.assertIsNone(live.draw_ask("Person: draw a heron\nPuffs: Here it is.\nPerson: thanks, that's lovely"))


class Lookup(unittest.TestCase):
    def tools(self, ran):
        t = ns(definitions=lambda: [{"name": n, "description": "", "input_schema": {}} for n in ("draw", "vault_search")],
               lists_for_brain=lambda: "", memories=lambda: [])
        def run(n, a):
            ran.append((n, a))
            return ("Drawing it on their screen now.", False)
        t.run = run
        return t

    def gpt(self, talk, replies, cfg=None):
        live._Turn.saved.clear()
        ran, sent = [], []
        def post(key, body):
            sent.append(json.loads(json.dumps(body)))
            out = replies.pop(0)
            return {"status": "completed", "output": out, "usage": {"input_tokens": 10, "output_tokens": 1}}
        said, _ = live.gpt_lookup(cfg or {}, "k", tools=self.tools(ran), post=post)(talk)
        return said, ran, sent

    def claude(self, talk, replies):
        live._Turn.saved.clear()
        ran, sent = [], []
        def create(**kw):
            sent.append(kw)
            return ns(content=replies.pop(0), stop_reason="end_turn", usage={"input_tokens": 10, "output_tokens": 1})
        fake = ns(Anthropic=lambda **k: ns(messages=ns(create=create)))
        with patch.dict(sys.modules, {"anthropic": fake}), patch("puffs_budget.cost_usd", lambda m, u: 0.0):
            said, _ = live.claude_lookup({}, tools=self.tools(ran))(talk)
        return said, ran, sent

    CORGI = "Person: Draw me an animated version of a Corgi doing the twist\nPuffs: Got it, drawing that now."

    def test_corgi_empty_reply_draws_by_rule(self):
        said, ran, sent = self.gpt(self.CORGI, [[]])
        self.assertEqual(ran, [("draw", {"subject": "a Corgi doing the twist", "animated": True})])
        self.assertEqual(said, live.DRAW_BY_RULE_SAID)
        self.assertEqual(len(sent), 1)          # no second paid request
        said, ran, _ = self.claude(self.CORGI, [[]])
        self.assertEqual(ran, [("draw", {"subject": "a Corgi doing the twist", "animated": True})])

    def test_a_refusal_in_words_still_draws_a_plain_ask(self):
        msg = [{"type": "message", "content": [{"type": "output_text", "text": "I couldn't find that."}]}]
        said, ran, _ = self.gpt(self.CORGI, [msg])
        self.assertEqual([n for n, _ in ran], ["draw"])

    def test_the_model_drawing_itself_is_left_alone(self):
        call = {"type": "function_call", "name": "draw", "arguments": json.dumps({"subject": "a corgi", "animated": True}),
                "call_id": "c"}
        done = [{"type": "message", "content": [{"type": "output_text", "text": "It's on your screen."}]}]
        said, ran, _ = self.gpt(self.CORGI, [[call], done])
        self.assertEqual(ran, [("draw", {"subject": "a corgi", "animated": True})])
        self.assertEqual(said, "It's on your screen.")

    def test_no_tool_no_words_is_asked_once_more_then_said_honestly(self):
        talk = "Person: what's the weather like?"
        msg = [{"type": "message", "content": [{"type": "output_text", "text": "Sunny."}]}]
        said, ran, sent = self.gpt(talk, [[], msg])
        self.assertEqual((said, ran, len(sent)), ("Sunny.", [], 2))
        self.assertEqual(sent[0]["input"], sent[1]["input"])    # the same question again
        said, ran, sent = self.gpt(talk, [[], []])
        self.assertEqual((said, len(sent)), (live.NOT_THROUGH, 2))
        said, _, sent = self.claude(talk, [[], []])
        self.assertEqual((said, len(sent)), (live.NOT_THROUGH, 2))
        self.assertNotIn("couldn't find", live.NOT_THROUGH)

    def test_music_with_no_words_after_it_says_what_the_speakers_said(self):
        for result, bad in (("Jazz, playing in the Office.", False), ("Not played: nothing there matches.", True)):
            t = ns(definitions=lambda: [{"name": "music", "description": "", "input_schema": {}}], lists_for_brain=lambda: "",
                   memories=lambda: [], run=lambda n, a: (result, bad))
            call = {"type": "function_call", "name": "music", "arguments": "{}", "call_id": "c"}
            left = [[call], []]
            said, _ = live.gpt_lookup({}, "k", tools=t, post=lambda k, b: {"status": "completed", "output": left.pop(0)})("Person: play jazz")
            self.assertEqual(said, result)
            use = ns(type="tool_use", name="music", input={}, id="c")
            turns = [[use], []]
            fake = ns(Anthropic=lambda **k: ns(messages=ns(create=lambda **kw: ns(content=turns.pop(0), stop_reason="end_turn", usage={}))))
            with patch.dict(sys.modules, {"anthropic": fake}), patch("puffs_budget.cost_usd", lambda m, u: 0.0):
                self.assertEqual(live.claude_lookup({}, tools=t)("Person: play jazz")[0], result)

    def test_the_earlier_talk_never_draws(self):
        talk = live.earlier_and_now([["you", "draw a heron"], ["puffs", "Done."]], [["you", "hello"]])
        msg = [{"type": "message", "content": [{"type": "output_text", "text": "Hi!"}]}]
        said, ran, _ = self.gpt(talk, [msg])
        self.assertEqual((said, ran), ("Hi!", []))

    def test_no_screen_never_draws_by_rule(self):
        msg = [{"type": "message", "content": [{"type": "output_text", "text": "I can't do that here."}]}]
        said, ran, _ = self.gpt(self.CORGI, [msg], cfg={"no_screen": True})
        self.assertEqual(ran, [])

    def test_the_repeat_guard_still_applies(self):
        # CallTools' guard answers DRAWN_SAID for the same picture within 3 minutes: said as a short line, not drawn
        live._Turn.saved.clear()
        t = self.tools([])
        t.run = lambda n, a: (mem.DRAWN_SAID, False)
        said, _ = live.gpt_lookup({}, "k", tools=t, post=lambda k, b: {"status": "completed", "output": []})(self.CORGI)
        self.assertEqual(said, "That one's already on your screen.")

    def test_never_couldnt_find_that_for_an_empty_answer(self):
        sent = []
        s = live.LiveSession.__new__(live.LiveSession)
        s._send = sent.append
        s._say("d1", "")
        self.assertEqual(sent[0]["content"], live.NOT_THROUGH)


if __name__ == "__main__":
    unittest.main()
