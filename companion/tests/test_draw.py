"""draw(subject): Puffs draws the picture itself (firmware draw.c); the bridge only passes the subject on.
In a live call as an 'L' frame (live.c reads "draw"), in an ask as an 'R' frame (talk.c reads "draw").
Offline: no OpenAI, no Anthropic."""
import json
import sys
import tempfile
import time
import types
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_bridge  # noqa: E402
import puffs_live  # noqa: E402
import puffs_live_link  # noqa: E402
import puffs_live_memory as mem  # noqa: E402
import puffs_tools  # noqa: E402
from tests.test_live import Base, QUIET  # noqa: E402


def frame(kind: bytes, payload: bytes) -> bytes:
    """[type][3-byte LE length][payload], as the bridge's _frame and the link write them."""
    return kind + len(payload).to_bytes(3, "little") + payload


class Tool(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.tools = puffs_tools.Tools({"vault": t.name, "folder": ""}, lambda what, result: None)

    def test_never_sends_them_to_messages(self):   # owner, 21 Dec 8:17 PM: they're already in it
        self.assertNotIn("appears in Messages", puffs_tools.DRAW_SAID)
        self.assertIn("never tell them to look in Messages", puffs_tools.DRAW_SAID)

    def test_the_tool_is_offered(self):
        d = {d["name"]: d for d in self.tools.definitions()}["draw"]
        self.assertEqual(d["description"], "Draw a quick, simple picture of something on Puffs' screen. Use it for any "
                                           "ask to draw, sketch, paint, illustrate or make a picture or image of something, "
                                           "the weather included: then draw only, with no weather report. If they change or "
                                           "refine a picture, still being drawn or already drawn, call draw again each time with the whole new "
                                           "description, every earlier change kept, the newest change first, under 300 characters. It can also make a short moving "
                                           "picture, a looping animation like a GIF: set animated true when they ask for it to move, "
                                           "dance, wave or be animated. It can't make a picture already drawn move: offer to draw it "
                                           "again, moving.")   # (22 Dec 12:24 PM: refine while drawing; 23 Dec: moving pictures)
        self.assertEqual(d["input_schema"]["properties"], {"subject": {"type": "string"}, "animated": puffs_tools.DRAW_ANIMATED, "change": puffs_tools.DRAW_CHANGE})
        self.assertEqual(d["input_schema"]["required"], ["subject"])

    def test_it_is_in_every_call_personal_or_not(self):
        for personal in (True, False):
            t = puffs_live._Turn({"voice_personal": personal}, mem.CallTools(self.tools, mem.About({}, "")),
                                 lambda: "", "Person: draw a cat")
            self.assertIn("draw", [d["name"] for d in t.defs], personal)
        self.assertIn("draw a picture", puffs_live.STYLE)          # the voice hands it to the Mac

    def test_drawing_only_notes_the_subject(self):
        out, bad = self.tools.run("draw", {"subject": "  a cat\nin a hat  "})
        self.assertEqual((out, bad), (puffs_tools.DRAW_SAID, False))
        self.assertEqual(self.tools.last_draw, "a cat in a hat")
        self.tools.run("draw", {"subject": "x" * 500})
        self.assertEqual(len(self.tools.last_draw), 320)          # the keychain's DRAW_SUBJECT_MAX
        self.assertTrue(self.tools.run("draw", {"subject": " "})[1])


class Live(unittest.TestCase):
    def test_a_call_tells_the_keychain_to_draw(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        tools, told = puffs_tools.Tools({"vault": t.name, "folder": ""}, lambda what, result: None), []
        out, bad = mem.CallTools(tools, mem.About({}, ""), {}, lambda **k: told.append(k)).run("draw", {"subject": "a cat"})
        self.assertEqual((out, bad, told), (puffs_tools.DRAW_SAID, False, [{"draw": "a cat"}]))
        self.assertIsNone(tools.last_draw)                          # once

    def test_the_exact_L_frame(self):
        sent = []

        def make(on_text, on_state, voice, about):
            def start(offer):
                on_state("looking", draw="a cat")
                on_state("ended")
                return "sdp"
            return types.SimpleNamespace(start=start, stop=lambda: None)
        puffs_live_link.Link(make, QUIET).call("offer", "marin", lambda k, p: sent.append((k, p)))
        self.assertEqual(sent[1], (b"L", b'{"s": "looking", "why": "", "draw": "a cat"}'))
        self.assertEqual(frame(*sent[1]), b'L,\x00\x00{"s": "looking", "why": "", "draw": "a cat"}')

    def test_the_call_waits_for_the_picture(self):
        """The link's tell holds the session's quiet ending for DRAW_HOLD_S."""
        got = {}

        def lookup_for(cfg, key, facts, tools):
            got["tools"] = tools
            return lambda talk: ("", 0.0)
        with tempfile.TemporaryDirectory() as d, \
                patch.object(puffs_live, "ledger", lambda *_: types.SimpleNamespace(spent=lambda: 0.0, monthly_usd=15)), \
                patch.object(puffs_live, "key", lambda: "sk-test-not-real"), \
                patch.object(puffs_live, "voice", lambda *_: "marin"), \
                patch.object(puffs_live, "lookup_for", lookup_for):
            tools = puffs_tools.Tools({"vault": d, "folder": ""}, lambda what, result: None)
            link = puffs_live_link.start({"live_voice": True}, tools, None, log=QUIET)
            states = []
            s = link.make_session(lambda *a: None, lambda st, **k: states.append((st, k)), "marin", "")
            self.assertEqual(s.held, 0.0)
            got["tools"].run("draw", {"subject": "a cat"})
        self.assertEqual(states, [("looking", {"draw": "a cat"})])
        self.assertGreater(s.held, time.monotonic() + puffs_live.DRAW_HOLD_S - 5)
        self.assertEqual(puffs_live.DRAW_HOLD_S, 150)


class Quiet(Base):
    def test_held_then_quiet(self):
        with patch.object(puffs_live, "QUIET_SECONDS", 0.2):
            s = self.live()
            s.hold(1.5)
            self.assertFalse(s.done.wait(0.8))                   # quiet, but a picture is on its way
            self.assertTrue(s.done.wait(5))                       # then it ends as usual


class Ask(unittest.TestCase):
    def test_the_exact_R_frame(self):
        self.assertEqual(puffs_bridge.draw_frame("a cat"), b'{"draw": "a cat"}')
        self.assertEqual(frame(b"R", puffs_bridge.draw_frame("a cat")), b'R\x11\x00\x00{"draw": "a cat"}')

    def test_the_ask_sends_it_once(self):
        src = Path(puffs_bridge.__file__).read_text()
        self.assertIn("brain.tools.last_draw = None\n                brain.tools.last_draw_anim = False\n                brain.tools.music_card = None", src)   # each ask
        self.assertIn('self._frame(b"R", draw_frame(dr, getattr(brain.tools, "last_draw_anim", False) is True))', src)


class Moving(unittest.TestCase):   # 23 Dec: Puffs said it couldn't make things move; draw can (animated drawings)
    def test_a_moving_ask_carries_animated(self):
        self.assertEqual(puffs_bridge.draw_frame("a fox", True), b'{"draw": "a fox", "animated": true}')
        t = puffs_tools.Tools.__new__(puffs_tools.Tools)
        t.log_activity = lambda *a, **k: None
        t._str = lambda v, n: v
        t.t_draw("a dancing fox", animated=True)
        self.assertTrue(t.last_draw_anim)
        t.t_draw("a fox")
        self.assertFalse(t.last_draw_anim)

    def test_every_call_and_claude_know_it_can_move(self):
        self.assertIn("moving picture", puffs_tools.DRAW_DESCRIPTION)            # Claude (and the Mac's GPT, same tools)
        self.assertIn("offer to draw it again, moving", puffs_tools.DRAW_DESCRIPTION)
        import puffs_live
        src = Path(puffs_live.__file__).read_text()
        self.assertIn("draw can make a moving picture too (animated true)", src)   # the Mac-minted call's backend
        self.assertIn("asking you to draw a picture, a moving one too", src)        # the voice side hands it over
        mem = (Path(puffs_tools.__file__).parent / "puffs_live_memory.py").read_text()
        self.assertIn('**({"animated": True} if getattr(self._tools, "last_draw_anim", False) is True else {})', mem)
        fw = (Path(puffs_tools.__file__).parents[1] / "firmware" / "main")
        h = (fw / "draw_logic.h").read_text()                                    # GPT on Puffs with the Mac off
        self.assertIn("It can make a moving picture too", h)
        self.assertIn("never say you can't make things move", h)
        self.assertEqual((fw / "live_tools_logic.h").read_text().count("drawing, moving pictures too"), 3)


if __name__ == "__main__":
    unittest.main()
