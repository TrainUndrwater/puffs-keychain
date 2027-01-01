"""Puffs' own drawings count in the month's OpenAI meter at a fixed estimate (24 Dec): the keychain pays OpenAI
itself and never reads the usage block, so the bridge counts each finished drawing from the log lines Puffs pushes."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_bridge  # noqa: E402

LINES = ('2026-12-24 07:44:11 +45185s drawing (animated) "A goofy cartoon crow...": drawn, 200 in 60717 ms, 1 try, 658 KB\n'
         '2026-12-24 07:44:11 +45185s drawing "A goofy cartoon crow...": 9 of its frames made in 2959 ms, 464x464\n'
         '2026-12-24 07:50:00 +45500s drawing "a fox": drawn, 200 in 9000 ms, 1 try, 98 KB\n'
         '2026-12-24 07:51:00 +45560s drawing "a cat": not drawn: OpenAI said 429\n')


class Cost(unittest.TestCase):
    def setUp(self):
        puffs_bridge._drawn_seen.clear()

    def test_each_finished_drawing_once(self):
        self.assertAlmostEqual(puffs_bridge.drawing_usd(LINES), puffs_bridge.DRAW_USD_ANIMATED + puffs_bridge.DRAW_USD_STILL)
        self.assertEqual(puffs_bridge.drawing_usd(LINES), 0.0)            # pushed again: not counted twice
        self.assertEqual(puffs_bridge.DRAW_USD_ANIMATED, 0.0323)         # the measured fox test

    def test_a_search_of_its_own_once(self):
        line = "2026-12-31 16:00:00 +90s place ahead: looked up here, ready, status 200, 1 tries, 1 today, $0.043, 21000 ms, internal RAM 60 KB, PSRAM 900 KB, $0.21 this month\n"
        self.assertAlmostEqual(puffs_bridge.lookup_usd(line), 0.043)
        self.assertEqual(puffs_bridge.lookup_usd(line), 0.0)
        self.assertEqual(puffs_bridge.lookup_usd(line.replace("looked up here", "from the Mac")), 0.0)      # the Mac counted that one itself

    def test_the_push_counts_it(self):
        src = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()
        b = src[src.index('if self.path == "/batlog":'):]
        b = b[:b.index('if self.path == "/ota/report":')]
        self.assertIn("usd = drawing_usd(lines)", b)
        self.assertIn("lines = body.decode(", b)
        self.assertIn("DRAW_LEDGER.spend(usd)", b)
        self.assertIn("usd = lookup_usd(lines)", b)
        self.assertIn("DRAW_LEDGER = puffs_live.ledger(cfg, log)", src)


if __name__ == "__main__":
    unittest.main()
