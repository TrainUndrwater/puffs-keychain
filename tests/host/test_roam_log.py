"""26 Dec: the roam look's result went only to events.log on the card, which the Mac doesn't read. Now both lines
reach battery.log (AP labels and dBm only), and a weak signal held back from a look (busy, or a new build settling)
says so at most once per 10 min."""
import ctypes, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
MIN = 60 * 1000


class Roam(ctypes.Structure):
    _fields_ = [("weak_since", ctypes.c_int64), ("last_look", ctypes.c_int64)]


class HeldNote(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = Path(tempfile.mkdtemp()) / "roam.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "wifi_roam_logic.c")], check=True)
        L = ctypes.CDLL(str(so))
        L.roam_held_note.argtypes = [ctypes.POINTER(Roam), ctypes.c_int, ctypes.c_int64, ctypes.c_bool, ctypes.c_bool,
                                     ctypes.POINTER(ctypes.c_int64)]
        L.roam_held_note.restype = ctypes.c_bool
        cls.L = L

    def note(self, r, last, rssi, t, idle=True, settled=True):
        return self.L.roam_held_note(ctypes.byref(r), rssi, t, idle, settled, ctypes.byref(last))

    def test_once_per_ten_minutes_while_busy(self):
        r, last = Roam(5 * MIN, 0), ctypes.c_int64(0)
        self.assertTrue(self.note(r, last, -82, 7 * MIN, idle=False))
        self.assertFalse(self.note(r, last, -82, 8 * MIN, idle=False))
        self.assertFalse(self.note(r, last, -82, 16 * MIN, settled=False))
        self.assertTrue(self.note(r, last, -82, 17 * MIN, settled=False))

    def test_quiet_otherwise(self):
        last = ctypes.c_int64(0)
        self.assertFalse(self.note(Roam(5 * MIN, 0), last, -82, 7 * MIN))               # idle and settled: it looks
        self.assertFalse(self.note(Roam(5 * MIN, 0), last, -60, 7 * MIN, idle=False))   # not weak
        self.assertFalse(self.note(Roam(5 * MIN, 0), last, 0, 7 * MIN, idle=False))     # not connected
        self.assertFalse(self.note(Roam(0, 0), last, -82, 7 * MIN, idle=False))         # weak only just now
        self.assertFalse(self.note(Roam(6 * MIN + 30000, 0), last, -82, 7 * MIN, idle=False))   # under a minute
        self.assertFalse(self.note(Roam(1, 0), last, -82, 30000, idle=False))            # the first minute
        self.assertEqual(last.value, 0)

    def test_wired(self):
        s = (FW / "sync.c").read_text()
        tick = s[s.index("static void roam_tick"):s.index("static void home_scan_tick")]
        self.assertLess(tick.index("roam_should_look("), tick.index("roam_held_note(&s_roam, avg, now, idle, settled, &held_note)"))
        self.assertIn('use_log("wifi: weak (%d dBm) but %s, no look", ap.rssi, !idle ? "busy" : "settling");', tick)
        self.assertIn('use_log("wifi: weak at AP %c (%d dBm), %d heard, none %d dB better", a, cur.rssi, k, bar);', s)
        self.assertIn('use_log("wifi: moving from AP %c (%d dBm) to AP %c (%d dBm, channel %d), %d in the last hour"', s)
        ev = s[s.index("if (s_roam_scanning) {   // the weak-signal look"):][:2500]
        self.assertNotIn("MACSTR", ev)   # labels only, no addresses
        for call in ev.split("use_log(")[1:]:
            self.assertNotIn("ssid", call.split(";")[0])   # no network name or BSSID in the battery.log lines
        for line in ("wifi: moving from AP %c (%d dBm) to AP %c (%d dBm, channel %d), %d in the last hour",):
            self.assertLess(len(line % ("A", -90, "B", -60, 11, 6)), 112)


if __name__ == "__main__":
    unittest.main()
