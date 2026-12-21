"""Turns answered without Claude stay in the conversation (owner, 20 Dec 6:57 PM: "it needs some sort of
persistence in terms of a few messages"): Tell Puffs, a tapped alert and music were never in its history."""
import sys
import time
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_bridge


class TalkIsRemembered(unittest.TestCase):
    def brain(self, kind="api"):
        return puffs_bridge.Brain({"brain": kind, "memory_minutes": 15})

    def test_the_exchange_is_in_the_history(self):
        b = self.brain()
        b.note_exchange('that\'s the mail truck (about the camera video "A truck", Driveway)', "Got it.")
        self.assertEqual([m["role"] for m in b.history], ["user", "assistant"])
        self.assertIn("about the camera video", b.history[0]["content"])

    def test_claude_code_is_told_at_the_next_ask(self):
        b = self.brain("claude-code")
        b.note_exchange("that's Alex (about the camera video)", "Got it.")
        heard = []
        def fake(text):
            heard.append(text)
            return "Hi."
            yield
        b._claude_code_stream = fake
        list(b.ask_stream("who was it?"))
        list(b.ask_stream("and now?"))
        self.assertIn("that's Alex (about the camera video)", heard[0])
        self.assertTrue(heard[0].endswith("who was it?"))
        self.assertEqual(heard[1], "and now?")   # told once

    def test_a_correction_belongs_to_the_video(self):
        b = self.brain()
        self.assertIsNone(b.follow_up("no, that was Alex"))   # nothing to correct
        b.talked_about("c1", "that's a stranger")
        self.assertEqual(b.follow_up("No, that was Alex at the door")["id"], "c1")
        self.assertIsNone(b.follow_up("what's the weather tomorrow"))
        self.assertIsNotNone(b.follow_up("actually it was Sam"))
        self.assertIsNone(b.follow_up("no, that was Alex"))   # four turns on: no longer about it
        b.talked_about("c1", "x")
        b.last_about["at"] = time.time() - 16 * 60
        self.assertIsNone(b.follow_up("no, that was Alex"))

    def test_the_bridge_keeps_every_quick_turn(self):
        src = (Path(puffs_bridge.__file__)).read_text()
        self.assertIn("elif quick and not test_mock_mode():", src)
        self.assertIn("brain.note_exchange(kept, answer)", src)
        self.assertIn('cameras.teach(was["id"], question, fix=was["said"])', src)
        self.assertIn('said = f"{said.strip()} {cameras.asking(about)}"', src)      # asked by voice about a video
        self.assertIn("said = f\"{question} {cameras.asking(was['id'])}\"", src)   # and a follow-up on it


if __name__ == "__main__":
    unittest.main()
