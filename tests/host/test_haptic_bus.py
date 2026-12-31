"""27 Dec 20:03: from the first I2C timeout on the DA7280's own bus every buzz failed, its stop too, until a reboot
("haptics crashed"). Now a dropped buzz whose stop also fails recovers the bus (hb_recover: the driver's reset, else
the bus and device made anew), then stops again. The rebuild frees s_dev, so it must never meet another task's use
of the handle: the haptic task owns s_dev/s_bus, and every path from another task takes s_bus_mx, which the recovery
holds from the reset to the stop after it. Checked statically below, plus the recovery's steps on a fake chip."""
import ctypes, re, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
H = (FW / "haptic.c").read_text()

RESET, PROBE, REBUILD = range(3)
OP = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p)


class Ops(ctypes.Structure):
    _fields_ = [("reset", OP), ("probe", OP), ("rebuild", OP), ("ctx", ctypes.c_void_p)]


class FakeChip:
    """The haptic bus as the recovery sees it: stuck until the step that frees it, then answering."""
    def __init__(self, freed_by):
        self.freed_by, self.ok, self.log = freed_by, False, []

    def ops(self):
        def step(kind):
            def f(_):
                self.log.append(kind)
                if kind == PROBE: return 0 if self.ok else 1
                if kind == self.freed_by: self.ok = True
                return 0 if kind != REBUILD or self.freed_by == REBUILD else 1
            return OP(f)
        self._keep = Ops(step(RESET), step(PROBE), step(REBUILD), None)
        return self._keep


def functions(src):
    """name -> (is_static, body) for every function defined at the top level of a C file."""
    out = {}
    for m in re.finditer(r"^(static\s+)?[A-Za-z_][\w \*]*?\b(\w+)\(([^;{}()]*)\)[ \t]*(?://[^\n]*)?\s*\{", src, re.M):
        start = m.end()
        depth, i = 1, start
        while depth:
            c = src[i]
            depth += c == "{"
            depth -= c == "}"
            i += 1
        out[m.group(2)] = (bool(m.group(1)), src[start:i - 1])
    return out


F = functions(H)
# What reaches the haptic bus or its handle directly
BUS = re.compile(r"\bs_dev\b|\bs_bus\b|\bi2c_master_\w+\(|\bi2c_del_master_bus\(")


def calls(body):
    return {n for n in re.findall(r"\b(\w+)\s*\(", body) if n in F}


def touches(name, seen=None):
    """Does this function reach the bus, itself or through the file's own functions it calls?"""
    seen = seen if seen is not None else set()
    if name in seen: return False
    seen.add(name)
    b = F[name][1]
    return bool(BUS.search(b)) or any(touches(c, seen) for c in calls(b))


class Recovery(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "hb.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "haptic_bus_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.hb_recover.argtypes = [ctypes.POINTER(Ops)]
        cls.lib.hb_recover.restype = ctypes.c_int

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def recover(self, chip):
        return self.lib.hb_recover(ctypes.byref(chip.ops()))

    def test_driver_reset_enough(self):
        chip = FakeChip(RESET)
        self.assertEqual(self.recover(chip), 1)
        self.assertEqual(chip.log, [RESET, PROBE])   # never tears the bus down when the reset was enough

    def test_rebuilds_when_reset_isnt_enough(self):
        chip = FakeChip(REBUILD)
        self.assertEqual(self.recover(chip), 2)
        self.assertEqual(chip.log, [RESET, PROBE, REBUILD, PROBE])

    def test_gives_up_cleanly(self):
        chip = FakeChip(None)
        self.assertEqual(self.recover(chip), 0)
        self.assertEqual(chip.log, [RESET, PROBE, REBUILD])   # a failed rebuild isn't probed

    def test_timeout_then_recovery_then_next_buzz_works(self):
        # as seen in use: a buzz's write times out, its stop fails, the bus is rebuilt, the next buzz goes through
        state = {"stuck": True}
        bus = lambda: 0x103 if state["stuck"] else 0
        self.assertNotEqual(bus(), 0)                 # the buzz's write: timeout, dropped
        self.assertNotEqual(bus(), 0)                 # its stop: failed too, so recovery
        ops = Ops(OP(lambda _: 0), OP(lambda _: 1 if state["stuck"] else 0),
                  OP(lambda _: state.update(stuck=False) or 0), None)
        self.assertEqual(self.lib.hb_recover(ctypes.byref(ops)), 2)
        self.assertEqual([bus() for _ in range(4)], [0, 0, 0, 0])   # next buzz: every write through


class Wiring(unittest.TestCase):
    def test_built(self):
        self.assertIn('"haptic_bus_logic.c"', (FW / "CMakeLists.txt").read_text())

    def test_recovery_only_after_a_failed_stop(self):
        g = F["buzz_guard_end"][1]
        fail = g.index("if (e != ESP_OK) {")
        self.assertLess(fail, g.index("wd_disarm();"))
        self.assertLess(g.index("wd_disarm();"), g.index("rec = bus_recover_after_timeout(&e);"))
        self.assertIn("TALLY(stuck);", g)

    def test_haptic_bus_only(self):
        for f in ("rec_rebuild", "rec_reset", "rec_probe", "stop_now", "bus_recover_after_timeout"):
            b = F[f][1]
            self.assertNotIn("board_i2c", b)
            self.assertNotIn("bsp_", b)
        self.assertIn("try_pins(s_sda, s_scl)", F["rec_rebuild"][1])
        self.assertIn("bus_recover(s_sda, s_scl);", F["rec_rebuild"][1])

    def test_no_second_task_after_a_failed_rebuild(self):
        # a look only while never found (s_sda < 0); after a failed rebuild the haptic task's own retry instead
        self.assertIn("if (!s_q && s_sda < 0) {", F["retry_ask"][1])
        self.assertNotIn("haptic_start", F["haptic_ensure"][1])   # no probe from the caller's task


class LockProof(unittest.TestCase):
    """No other task can use s_dev while the recovery swaps it."""

    def test_handle_written_only_at_boot_or_under_the_lock(self):
        writers = {n for n, (_, b) in F.items() if re.search(r"\bs_dev\s*=[^=]", b)}
        self.assertEqual(writers, {"add_dev", "rec_rebuild"})
        callers = {n for n, (_, b) in F.items() if "add_dev()" in b}
        self.assertEqual(callers, {"haptic_bring_up", "rec_rebuild"})
        rb_users = {n for n, (_, b) in F.items() if re.search(r"\brec_rebuild\b", b) and n != "rec_rebuild"}
        self.assertEqual(rb_users, {"bus_recover_after_timeout"})
        r = F["bus_recover_after_timeout"][1]
        lock, run, unlock = r.index("BUS_LOCK("), r.index("hb_recover(&ops)"), r.index("BUS_UNLOCK()")
        self.assertLess(lock, run)
        self.assertLess(run, unlock)
        self.assertLess(r.index("stop_now()"), unlock)   # the stop after it too
        self.assertIn("if (!BUS_LOCK(", r)               # never runs without it
        # the lock exists before the device does
        s = F["haptic_bring_up"][1]
        self.assertLess(s.index("s_bus_mx = xSemaphoreCreateMutex()"), s.index("add_dev()"))

    def test_recovery_runs_on_the_haptic_task_only(self):
        # buzz_guard_end is reached only from the players, which only the haptic task runs
        users = {n for n, (_, b) in F.items() if "buzz_guard_end(" in b and n != "buzz_guard_end"}
        self.assertEqual(users, {"play_seq", "play_events"})
        for p in ("play_seq", "play_events", "play"):
            for n, (static, b) in F.items():
                if re.search(r"\b%s\(" % p, b) and n not in ("play_seq", "play_events", "play"):
                    self.assertIn(n, {"haptic_task"}, f"{p} called from {n}")

    def test_every_other_task_path_takes_the_lock(self):
        # entry points from other tasks: every public function, and the callbacks handed to IDF
        entries = {n for n, (static, _) in F.items() if not static} | {"wd_cb", "haptic_shutdown"}
        # boot only (before the haptic task and its lock users exist)
        boot = {"haptic_start", "haptic_start_here"}
        # only test whether the handle is there (a pointer read, no transfer)
        flag = {"haptic_present", "haptic_ensure", "haptic_busy", "haptic_wait_idle", "haptic_play", "haptic_remeasure",
                "haptic_play_seq", "haptic_play_events", "haptic_click", "haptic_play_named", "haptic_stop"}
        for n in sorted(entries - boot):
            b = F[n][1]
            if n in flag:
                no_ptr = re.sub(r"\bhaptic_present\(\)", "", b)
                self.assertFalse(touches_except_present(n), f"{n} reaches the bus")
                continue
            if not touches(n): continue
            self.assertIn("BUS_LOCK(", b, f"{n} reaches the bus without s_bus_mx")
            if n != "haptic_shutdown": self.assertIn("BUS_UNLOCK()", b, n)   # it keeps it, up to the restart
            first = BUS.search(b)
            for c in calls(b):
                if touches(c) and c != "haptic_present":
                    m = re.search(r"\b%s\s*\(" % c, b)
                    first = m if not first or m.start() < first.start() else first
            self.assertLess(b.index("BUS_LOCK("), first.start(), f"{n}: bus before the lock")
            self.assertTrue(re.search(r"BUS_LOCK\([^)]*\)\)?\s*\)?[^\n]*\n\s*if \(!?s_dev|!s_dev\)", b) or "|| !s_dev" in b
                            or "if (s_dev)" in b, f"{n}: s_dev not checked under the lock")

    def test_stop_writes_nothing(self):
        b = F["haptic_stop"][1]
        self.assertFalse(BUS.search(b))
        self.assertNotIn("drive_off", b)
        self.assertNotIn("wr(", b)

    def test_watchdog_never_waits_for_the_lock(self):
        b = F["wd_cb"][1]
        self.assertIn("BUS_LOCK(0)", b)   # esp_timer's task: tried, never blocked; missed, again 5 ms on


def touches_except_present(name, seen=None):
    """As touches(), with haptic_present's own pointer test allowed (no transfer)."""
    seen = seen if seen is not None else set()
    if name in seen or name == "haptic_present": return False
    seen.add(name)
    b = F[name][1]
    return bool(BUS.search(b)) or any(touches_except_present(c, seen) for c in calls(b))


if __name__ == "__main__":
    unittest.main()
