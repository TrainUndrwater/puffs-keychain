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
        for w in ("Puffs", "Ollie", "Juniper", "Finn", "Pip", "snow", "favorite"):
            self.assertIn(w, h)
        for w in ("Moss", "Tansy", "Fox", "Santa"):   # 27 Dec: hidden faces
            self.assertNotIn(w, puffs_sync.WORD_HINTS)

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
        self.assertIn("quietly pick the most likely meaning", p)
        self.assertIn("trying the R version", p)
        self.assertIn("Never ask them to repeat or confirm", p)
        self.assertIn("never correct or comment on how they say words", p)
        self.assertNotIn("Did you mean snow", p)   # owner, 13 Dec: no asking back


class FinalModel(unittest.TestCase):
    def test_question_uses_the_bigger_model_live_caption_does_not(self):
        src = Path(puffs_bridge.__file__).read_text()
        self.assertEqual(src.count("puffs_sync.transcribe_final(cfg"), 1)

    def test_falls_back_when_missing_or_slow(self):
        import subprocess
        calls = []
        def fake(cfg, wav, model=None, timeout=None):
            calls.append(model)
            if model:
                raise subprocess.TimeoutExpired("whisper-cli", timeout)
            return "small"
        with mock.patch.object(puffs_sync, "transcribe", fake), \
             mock.patch.object(puffs_sync, "final_model", lambda cfg: "/x/big.bin"):
            self.assertEqual(puffs_sync.transcribe_final({}, Path("a.wav")), "small")
        self.assertEqual(calls, ["/x/big.bin", None])
        with mock.patch.object(puffs_sync, "final_model", lambda cfg: None), \
             mock.patch.object(puffs_sync, "transcribe", lambda cfg, wav, **k: "small"):
            self.assertEqual(puffs_sync.transcribe_final({}, Path("a.wav")), "small")


if __name__ == "__main__":
    unittest.main()
