"""23 Dec 12:05 PM restart loop: 3,766 old clips in the card's inbox made the recordings count at boot outlast the
20 s freeze check while the face streamed. The count stops at a cap, and each minute the battery log carries the
face's card reads (slowest) and the inbox count with how long it took."""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


class InboxCountCapped(unittest.TestCase):
    def test_count_stops_at_the_cap(self):
        h = (FW / "storage.h").read_text()
        self.assertIn("#define STORAGE_INBOX_COUNT_MAX 500", h)
        s = (FW / "storage.c").read_text()
        f = s[s.index("int storage_count_inbox(void)"):]
        f = f[:f.index("\n}\n")]
        self.assertIn("++count >= STORAGE_INBOX_COUNT_MAX) break;", f)

    def test_card_line_in_the_battery_log(self):
        m = (FW / "main.c").read_text()
        self.assertIn('"card: face %s %dpx %u reads %u KB, slowest %u ms; inbox %d%s (counted in %d ms)"', m)
        self.assertIn("sprites_read_stats_take(&rn, &rmax, &rkb)", m)
        spr = (FW / "sprites.c").read_text()
        rd = spr[spr.index("static size_t read_all_b(int fd, uint8_t *dst, size_t n, bool use_bounce)\n{"):]
        rd = rd[:rd.index("\n}\n")]
        self.assertIn("read_all_inner(fd, dst, n, use_bounce)", rd)
        self.assertIn("if (ms > s_rd_max_ms) s_rd_max_ms = ms;", rd)
        nav = (FW / "nav.c").read_text()
        task = nav[nav.index("static void card_count_task(void *arg)"):]
        task = task[:task.index("\n}\n")]
        self.assertIn("s_card_scan_ms =", task)


if __name__ == "__main__":
    unittest.main()
