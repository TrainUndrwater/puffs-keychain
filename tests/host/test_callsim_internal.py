"""iram-2: callsim took only 8 KB of internal RAM, a real call ~26 KB (27 Dec, by itself: from 26 KB to 0 at talk,
largest block 7 KB throughout). Now a real call's take in its pieces, never leaving under 8 KB free (a skipped piece is
logged as short), and its log line has internal free/largest before, low during the hold, and after."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

M = Path(__file__).resolve().parents[2] / "firmware" / "main"
KB = 1024


def body(src, sig):
    s = src[src.index(sig):]
    return s[:s.index("\n}\n")]


class CallsimInternal(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = Path(tempfile.mkdtemp()) / "gate.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-I", str(M), "-o", str(so), str(M / "live_gate_logic.c")], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.L.live_sim_int_take.argtypes = [ctypes.c_size_t, ctypes.c_size_t, ctypes.c_size_t]
        cls.L.live_sim_int_take.restype = ctypes.c_bool
        cls.kb = list((ctypes.c_uint8 * 7).in_dll(cls.L, "live_sim_int_kb"))
        cls.live = (M / "live.c").read_text()

    def test_pieces_match_the_real_call(self):
        self.assertEqual(sum(self.kb), 26)        # from 26 KB to 0
        self.assertLessEqual(max(self.kb), 7)     # never over the 7 KB largest block it had
        self.assertGreater(len(self.kb), 1)
        self.assertIn("battery.log (27 Dec, by itself)", (M / "live_gate_logic.h").read_text())

    def run_sim(self, free):
        took = short = 0
        for b in self.kb:
            if self.L.live_sim_int_take(free, b * KB, 8 * KB):
                free -= b * KB
                took += b
            else:
                short += b
        return took, short, free

    def test_skip_rule_keeps_8_kb(self):
        self.assertEqual(self.run_sim(60 * KB), (26, 0, 34 * KB))   # room: all of it
        took, short, left = self.run_sim(26 * KB)                    # the real call's start: 18 KB taken at most
        self.assertGreaterEqual(left, 8 * KB)
        self.assertEqual(took + short, 26)
        self.assertGreater(short, 0)
        self.assertEqual(self.run_sim(8 * KB)[0], 0)                 # at the floor: nothing
        self.assertEqual(self.run_sim(5 * KB)[0], 0)                 # under it: nothing, no wraparound
        self.assertTrue(self.L.live_sim_int_take(10 * KB, 2 * KB, 8 * KB))
        self.assertFalse(self.L.live_sim_int_take(10 * KB - 1, 2 * KB, 8 * KB))

    def test_wired_and_logged(self):
        sim = body(self.live, "static void sim_task(void *arg)")
        self.assertIn("live_sim_int_take(heap_caps_get_free_size(MALLOC_CAP_INTERNAL), b, LIVE_SIM_INT_FLOOR_KB * 1024u)", sim)
        self.assertNotIn("heap_caps_malloc(8 * 1024, MALLOC_CAP_INTERNAL", sim)
        self.assertIn("if (fi < ilow) ilow = fi;", sim)
        self.assertIn('"callsim %u internal KB: before %u/%u low %u (sampled %u) after %u/%u, took %u of %u"', sim)
        # 28 Dec: the true low (the allocator's minimum, reset for the sim), not only the 100 ms samples (26 vs 19)
        start = sim.index("heap_caps_monitor_local_minimum_free_size_start();")
        read = sim.index("size_t itrue = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);")
        stop = sim.index("heap_caps_monitor_local_minimum_free_size_stop();")
        self.assertLess(sim.index("iram_trip_poll();"), start)                       # the since-boot low checked first
        self.assertLess(start, sim.index("live_sim_int_take("))                     # before anything is taken
        self.assertLess(sim.index("heap_caps_free(q[i]);", sim.index("i = 1; i < LIVE_SIM_INT_N")), read)   # after all freed
        self.assertLess(read, stop)
        self.assertLess(stop, sim.index("use_log("))
        self.assertIn("(unsigned)(itrue / 1024), (unsigned)(ilow / 1024)", sim)
        self.assertIn('"callsim: short by %u KB (internal kept over %d KB free)"', sim)
        self.assertLess(len("callsim 9999 internal KB: before 999/999 low 999 (sampled 999) after 999/999, took 26 of 26"), 112)
        for x in ("audio_", "esp_http_client", "live_rtc", "ui_micro_buzz", "haptic"):   # still silent
            self.assertNotIn(x, sim)
        self.assertIn("filled = s_sim_leave_kb ? sim_fill(s_sim_leave_kb) : 0;", sim)     # "callsim 80": slow memory squeezed, and given back
        self.assertLess(sim.index("sim_fill("), sim.index("sim_unfill();"))
        # every internal piece freed
        self.assertIn("for (int i = 0; i < LIVE_SIM_INT_N; i += 2) { heap_caps_free(q[i]); q[i] = NULL; }", sim)
        self.assertIn("for (int i = 1; i < LIVE_SIM_INT_N; i += 2) heap_caps_free(q[i]);", sim)


if __name__ == "__main__":
    unittest.main()
