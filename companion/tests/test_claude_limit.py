"""Claude's monthly limit stays $5 unless the config says otherwise: live voice (21 Dec) came with $15 for each provider,
and the owner had only been asked about installing it."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_budget  # noqa: E402


class ClaudeLimit(unittest.TestCase):
    def test_default(self):
        self.assertEqual(puffs_budget.DEFAULT_MONTHLY_USD, 5.0)
        here = Path(__file__).resolve().parents[1]
        self.assertIn('"monthly_usd": 5,   # Claude only;', (here / "puffs_bridge.py").read_text())   # what it really runs on


if __name__ == "__main__":
    unittest.main()
