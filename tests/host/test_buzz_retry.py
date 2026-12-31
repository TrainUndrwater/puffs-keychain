"""28 Dec: a haptic bus recovery whose rebuild failed left buzzes off until a reboot (s_dev NULL, every buzz turned
away by haptic_present). Now the next wanted buzz brings another try on the haptic task, at most every 10 s from the
failure or the last try (hb_retry_*, haptic_bus_logic.c), through the same recovery (s_bus_mx held, the haptic bus
only), logged "buzz: bus back after N tries" / "buzz: bus still down (try N)"."""
import ctypes, re, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
H = (FW / "haptic.c").read_text()


class Retry(ctypes.Structure):
    _fields_ = [("down", ctypes.c_bool), ("last_ms", ctypes.c_int64), ("tries", ctypes.c_int)]


def body(src, head):
    s = src[src.index(head):]
    return s[:s.index("\n}\n")]


class Cadence(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "hb.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "haptic_bus_logic.c")], check=True)
        L = cls.L = ctypes.CDLL(str(so))
        P = ctypes.POINTER(Retry)
        L.hb_retry_down.argtypes = [P, ctypes.c_int64]
        L.hb_retry_due.argtypes = [P, ctypes.c_int64]
        L.hb_retry_due.restype = ctypes.c_bool
        L.hb_retry_done.argtypes = [P, ctypes.c_bool]
        L.hb_retry_done.restype = ctypes.c_int

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def buzzes(self, r, times, back_on_try=None):
        """A buzz wanted at each time; the try numbered back_on_try brings the bus back. Returns [(t, try, back)]."""
        out = []
        for t in times:
            if self.L.hb_retry_due(ctypes.byref(r), t):
                n = r.tries
                back = back_on_try is not None and n >= back_on_try
                self.assertEqual(self.L.hb_retry_done(ctypes.byref(r), back), n)
                out.append((t, n, back))
        return out

    def test_up_never_tries(self):
        r = Retry()
        self.assertEqual(self.buzzes(r, range(0, 60000, 500)), [])

    def test_at_most_every_10_s_from_the_failure(self):
        r = Retry()
        self.L.hb_retry_down(ctypes.byref(r), 1000)
        got = self.buzzes(r, range(1000, 40000, 250))   # a tick every 250 ms: tries at 11, 21, 31 s
        self.assertEqual([t for t, _, _ in got], [11000, 21000, 31000])
        self.assertEqual([n for _, n, _ in got], [1, 2, 3])
        self.assertTrue(r.down)

    def test_only_when_a_buzz_is_wanted(self):
        r = Retry()
        self.L.hb_retry_down(ctypes.byref(r), 0)
        got = self.buzzes(r, [5000, 9999, 25000, 26000, 34000, 35000])   # quiet from 10 s to 25 s
        self.assertEqual([t for t, _, _ in got], [25000, 35000])

    def test_back_ends_the_down_state(self):
        r = Retry()
        self.L.hb_retry_down(ctypes.byref(r), 0)
        got = self.buzzes(r, range(0, 60000, 1000), back_on_try=2)
        self.assertEqual(got, [(10000, 1, False), (20000, 2, True)])   # "bus back after 2 tries", then no more
        self.assertFalse(r.down)
        self.assertEqual(r.tries, 0)

    def test_down_again_counts_afresh(self):
        r = Retry()
        self.L.hb_retry_down(ctypes.byref(r), 0)
        self.buzzes(r, [10000], back_on_try=1)
        self.L.hb_retry_down(ctypes.byref(r), 50000)
        got = self.buzzes(r, [55000, 60000])
        self.assertEqual(got, [(60000, 1, False)])


class Wiring(unittest.TestCase):
    def test_down_only_after_a_failed_rebuild(self):
        g = body(H, "static bool buzz_guard_end(")
        self.assertIn("if (rec == HB_REC_NONE && !s_dev)", g)
        self.assertLess(g.index("rec = bus_recover_after_timeout(&e);"), g.index("hb_retry_down(&s_retry"))

    def test_retry_runs_on_the_haptic_task_under_the_lock(self):
        t = body(H, "static void haptic_task(")
        self.assertIn("if (id == RETRY_SLOT) { bus_retry(); continue; }", t)
        self.assertIn("if (!s_dev) continue;", t)   # nothing queued before plays on a NULL handle
        b = body(H, "static void bus_retry(")
        self.assertIn("bus_recover_after_timeout(&e)", b)   # BUS_LOCK held from the rebuild to the stop
        self.assertIn('"buzz: bus back after %d tries', b)
        self.assertIn('"buzz: bus still down (try %d)"', b)
        self.assertIn("bus_why();", b)   # and what a new controller found
        self.assertEqual(H.count("bus_retry();"), 1)   # the one call: in the haptic task's loop

    def test_every_buzz_entry_asks(self):
        for head in ("void haptic_play(haptic_id_t id)", "void haptic_play_seq(", "bool haptic_play_events(",
                     "bool haptic_ensure(void)"):
            self.assertIn("retry_ask();", body(H, head), head)
        a = body(H, "static void retry_ask(void)\n{")
        self.assertIn("hb_retry_due(&s_retry, now)", a)
        self.assertIn("xQueueSend(s_q, &v, 0)", a)   # never waits, from any task
        self.assertNotRegex(a, r"\bs_dev\b|i2c_")      # no bus from the caller's task

    def test_haptic_pins_only(self):
        self.assertIn("bus_recover(s_sda, s_scl);", body(H, "static int rec_rebuild("))


if __name__ == "__main__":
    unittest.main()
