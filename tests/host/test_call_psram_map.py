"""A call short of PSRAM maps who holds it, once (26 Dec 7:04 PM: free fell to 38 KB in a call, cause unknown)."""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


class CallPsramMap(unittest.TestCase):
    def test_once_a_call_when_short(self):
        s = (FW / "live.c").read_text()
        look = s[s.index("static void mem_look(void)"):]
        look = look[:look.index("\n}\n")]
        self.assertIn("if (!s_ps_mapped && ps < CALL_PSRAM_MAP_KB * 1024) {", look)
        self.assertIn('mem_map("call low");', look)
        self.assertIn("#define CALL_PSRAM_MAP_KB 200", s)
        begin = s[s.index("static void mem_begin(void)"):][:300]
        self.assertIn("s_ps_mapped = false;", begin)   # again in the next call
        self.assertIn('#include "mem_note.h"', s)

    def test_a_call_drops_the_alerts_picture_and_never_remakes_it(self):
        s = (FW / "live.c").read_text()
        start = s[s.index("bool live_start(const char *voice"):][:500]
        busy = start.index("atomic_exchange(&s_busy, true)) return false;")
        self.assertGreater(start.index("watch_warm_free();"), busy)   # only once the call is really starting
        self.assertIn('#include "watch.h"', s)
        w = (FW / "watch.c").read_text()
        self.assertNotIn("warm_keep", w)   # nothing of Alerts is kept or made ahead any more (29 Dec)


if __name__ == "__main__":
    unittest.main()
