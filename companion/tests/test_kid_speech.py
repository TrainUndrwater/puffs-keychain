"""Helping Puffs understand a kid who is hard for speech-to-text (owner, 11 Dec 6:41):
word hints for whisper, and the brain guesses kindly instead of failing."""
import sys, unittest
from pathlib import Path
from unittest import mock
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_sync
import puffs_bridge


class WordHints(unittest.TestCase):
    def test_pals_and_kid_words(self):
        h = puffs_sync.word_hints()
        for w in ("Puffs", "Moss", "Tansy", "Juniper", "snow", "favorite"):
            self.assertIn(w, h)

    def test_local_file_adds_words(self):
        with mock.patch.object(puffs_sync, "HINTS_FILE", Path(__file__)):   # any readable file
            self.assertGreater(len(puffs_sync.word_hints()), len(puffs_sync.WORD_HINTS))
        with mock.patch.object(puffs_sync, "HINTS_FILE", Path("/nonexistent/hints.txt")):
            self.assertEqual(puffs_sync.word_hints(), puffs_sync.WORD_HINTS)

    def test_whisper_gets_the_prompt(self):
        src = Path(puffs_sync.__file__).read_text()
        self.assertIn('cmd += ["--prompt", hints]', src)


class KindGuessing(unittest.TestCase):
    def test_persona_guesses_kindly(self):
        p = puffs_bridge.PERSONA if hasattr(puffs_bridge, "PERSONA") else Path(puffs_bridge.__file__).read_text()
        self.assertIn("take your best guess at what they meant", p)
        self.assertIn("never correct how they say words", p)
        self.assertIn("never ask them to say it more clearly", p)


if __name__ == "__main__":
    unittest.main()
