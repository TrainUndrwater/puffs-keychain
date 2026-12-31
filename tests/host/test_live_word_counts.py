"""a question heard but not written down. At each call's end the log says, as counts only, how many
of your turns arrived on Puffs, how many got a row, and how many pieces were let go: the next miss shows where."""
import pathlib, unittest
FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


class Counts(unittest.TestCase):
    def test_wired(self):
        lv, lc = (FW / "live.c").read_text(), (FW / "live_chat.c").read_text()
        self.assertIn("s_piece_n--; s_piece_drop++; }", lv)
        self.assertIn("s_you_turns = s_puffs_turns = s_piece_drop = 0;", lv)
        self.assertIn("if (t != LIVE_TURN_MORE || !s_you[0]) s_you_rows++;", lc)
        self.assertIn('use_log_keep("live words: your turns heard %u, shown %u (%u late words joined); Puffs\' turns %u; pieces let go %u; "', lc)
        self.assertIn('"bubbles left empty %u, words in an earlier turn\'s bubble %u"', lc)   # both 0 now
        # A late run joined to the question counted as heard, not shown
        self.assertIn("if (!s_last_you && t == LIVE_TURN_MORE && s_you[0]) s_you_late++;", lc)
        self.assertIn('use_log("live first turn: %u words before the first answer", s_first_words);', lc)
        # Puffs began on a pause; its words are counted so your sentence stays in one row
        self.assertIn("if (!you) live_turn_said(&s_turns, s_bit);", lc)
        self.assertIn('if (pn && strchr(".!?", s_puffs[pn - 1]) && s_bit[0] >= \'A\' && s_bit[0] <= \'Z\') {', lc)
        self.assertIn("void live_word_counts(unsigned *you, unsigned *puffs, unsigned *dropped);", (FW / "live.h").read_text())
