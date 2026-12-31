"""a drawing asked as a call was hung up on went out on the call's closed line and was never drawn;
the Mac now hands it over on the keychain's check-in (companion puffs_live_link.py status_draw), each seq once."""
import unittest
from pathlib import Path

MAIN = Path(__file__).resolve().parents[2] / "firmware" / "main"


class DrawAfterHangUp(unittest.TestCase):
    def test_the_check_in_draws_each_seq_once(self):
        ms = (MAIN / "mac_status.c").read_text()
        self.assertIn('const cJSON *dr = cJSON_GetObjectItem(root, "draw");', ms)
        self.assertIn("dseq->valuedouble != s_draw_seq", ms)
        self.assertIn("s_draw_seq = dseq->valuedouble;", ms)
        self.assertIn('draw_start_change(dsub, cJSON_IsTrue(cJSON_GetObjectItem(dr, "animated")), cJSON_GetStringValue(cJSON_GetObjectItem(dr, "change")))', ms)
        # set before it starts: a second answer with the same seq can't start a second paid drawing
        self.assertLess(ms.index("s_draw_seq = dseq->valuedouble;"), ms.index("bool started = draw_start_change(dsub"))


if __name__ == "__main__":
    unittest.main()
