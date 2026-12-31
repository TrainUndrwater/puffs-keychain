"""Regression, 27 Dec 20:03-20:06 on dc832064: Music's ring turned, the first buzz timed out on the haptic bus and every
buzz after did too (stop included) until a reboot. Played through on the firmware's own logic: the ring's detents
(hl_detent_tick) and the recovery after a stuck stop (hb_recover); each transfer is one try (no retry on stage-15).
(The face part of buzz-ladder's version rode on 5ae9e621's stuck-hold face watchdog, not taken onto stage-15.)"""
import ctypes, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
TIMEOUT = 0x103
IO = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p)
OP = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p)


class Ops(ctypes.Structure):
    _fields_ = [("reset", OP), ("probe", OP), ("rebuild", OP), ("ctx", ctypes.c_void_p)]


class Bus:
    """The haptic bus of 20:03: stuck from the first timeout; the driver's reset doesn't free it, a rebuild does."""
    def __init__(self, stick_at):
        self.stick_at, self.n, self.stuck, self.t = stick_at, 0, False, 0
        self.ops = Ops(OP(lambda _: 0), OP(lambda _: 1 if self.stuck else 0), OP(self._rebuild), None)

    def io(self):
        self.n += 1
        if self.n == self.stick_at: self.stuck = True
        self.t += 20000 if self.stuck else 150
        return TIMEOUT if self.stuck else 0

    def _rebuild(self, _):
        self.stuck = False
        return 0


class RingStuckRegression(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        d = Path(cls.tmp.name)
        libs = {}
        for name, src in (("hb", "haptic_bus_logic.c"), ("lab", "haptic_lab_logic.c")):
            so = d / f"{name}.so"
            subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-I", str(FW), "-o", str(so), str(FW / src)], check=True)
            libs[name] = ctypes.CDLL(str(so))
        cls.hb, cls.lab = libs["hb"], libs["lab"]
        cls.hb.hb_recover.argtypes = [ctypes.POINTER(Ops)]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def buzz(self, bus):
        """One buzz as haptic.c plays it: setup write, drive write; a timeout drops it, its stop is tried, and a
        failed stop recovers the bus. Returns 'played' or 'dropped' (+ whether the bus was recovered)."""
        for reg in (0x13, 0x03, 0x0D):
            if bus.io():
                stop = bus.io()
                rec = self.hb.hb_recover(ctypes.byref(bus.ops)) if stop else -1
                return "dropped", rec
        return "played", -1

    def test_ring_timeout_recovers_next_buzz_works(self):
        bus = Bus(stick_at=4)            # the bus sticks on the second buzz's first write (Music open's tap)
        out, busy, pend = [], 0, ctypes.c_int(0)
        for step in range(6):            # the ring turned six steps
            pend.value = self.lab.hl_detent_pending(pend.value, 1, 1)
            if self.lab.hl_detent_tick(ctypes.byref(pend), busy) == 1:
                out.append(self.buzz(bus))
        self.assertEqual(out[0], ("played", -1))
        self.assertEqual(out[1], ("dropped", 2))      # stuck: the stop failed, the bus rebuilt
        self.assertTrue(all(o == ("played", -1) for o in out[2:]), out)   # every tick after plays: no reboot needed
        self.assertEqual(pend.value, 0)               # nothing queued behind

        self.assertEqual(self.buzz(bus), ("played", -1))   # and the buzz path still works after


if __name__ == "__main__":
    unittest.main()
