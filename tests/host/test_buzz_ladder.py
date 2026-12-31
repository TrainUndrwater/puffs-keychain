"""27 Dec 20:03-20:04 (Music's ring turned): every buzz timed out on the haptic bus. The ladder: one detent tick per
step crossed, played at once or dropped while a buzz still plays (never queued); haptic_stop writes no I2C from the
caller's task (the ring hold's stop wrote the bus from the LVGL task, mid-buzz or after the buzz had ended): the
playing buzz ends at its next step and the haptic task stops the motor itself."""
import ctypes, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
IDLE, PLAY, DROP = 0, 1, 2


def body(src, sig):
    s = src[src.index(sig):]
    return s[:s.index("\n}\n")]


class DetentTick(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "l.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(FW / "haptic_lab_logic.c"), "-I", str(FW)], check=True)
        cls.L = ctypes.CDLL(str(so))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def tick(self, pending, busy):
        p = ctypes.c_int(pending)
        return self.L.hl_detent_tick(ctypes.byref(p), busy), p.value

    def test_one_tick_per_step_played_at_once(self):
        self.assertEqual(self.tick(1, 0), (PLAY, 0))
        self.assertEqual(self.tick(0, 0), (IDLE, 0))

    def test_dropped_while_one_plays_never_queued(self):
        self.assertEqual(self.tick(1, 1), (DROP, 0))   # nothing left to play behind the buzz under way
        self.assertEqual(self.tick(0, 0), (IDLE, 0))

    def test_a_fast_turn_never_builds_a_backlog(self):
        # a ring turned fast: 40 steps in one move are one tick, capped at UI_DETENT_MAX = 1
        p = self.L.hl_detent_pending(0, 40, 1)
        self.assertEqual(p, 1)
        played = 0
        for busy in (0, 1, 1, 0):
            act, p = self.tick(p, busy)
            played += act == PLAY
            p = self.L.hl_detent_pending(p, 0, 1)
        self.assertEqual(played, 1)

    def test_wired(self):
        u = (FW / "ui_micro.c").read_text()
        t = body(u, "static void detent_tick(void *arg)")
        self.assertIn("hl_detent_tick(&pend, haptic_busy())", t)
        self.assertIn("if (act == HL_DET_DROP) { haptic_skipped(); return; }", t)   # counted as skipped
        self.assertIn("#define UI_DETENT_MAX 1", (FW / "ui_micro.h").read_text())


class StopWithoutI2C(unittest.TestCase):
    def test_haptic_stop_writes_nothing(self):
        h = (FW / "haptic.c").read_text()
        s = body(h, "void haptic_stop(void)")
        for no in ("drive_off", "wr(", "i2c_master"):
            self.assertNotIn(no, s)
        self.assertIn("if (s_busy) s_stop_req = true;", s)   # a buzz that already ended gets no stop
        self.assertIn("s_stop_req = false;", body(h, "static void buzz_guard_on(void)"))
        self.assertEqual(h.count("if (CUT_IN()"), 3)        # both players' step loops and the memory wait
        self.assertNotIn("if (uxQueueMessagesWaiting(s_q)) { done", h)

    def test_hold_still_cuts_a_tick(self):
        u = (FW / "ui_micro.c").read_text()
        self.assertIn("if (haptic_busy()) haptic_stop();", body(u, "bool ui_micro_hold_buzz(void)"))


if __name__ == "__main__":
    unittest.main()
