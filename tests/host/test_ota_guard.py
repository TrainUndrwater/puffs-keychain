"""26 Dec: a new build is marked good only once it has an address on the Wi-Fi; one that never joins stayed unmarked
and couldn't take the next fix. Now: unmarked with no Wi-Fi for 10 minutes, one restart (the bootloader rolls it
back), never through a call, recording or clip, never once marked good, and never because the Mac is asleep."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
MIN = 60000


class OtaGuard(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = Path(tempfile.mkdtemp()) / "otag.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "ota_guard_logic.c")], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.L.ota_guard_restart.argtypes = [ctypes.c_int64, ctypes.c_int64, ctypes.c_bool, ctypes.c_bool, ctypes.c_bool]
        cls.L.ota_guard_restart.restype = ctypes.c_bool

    def r(self, now, pending=True, wifi=False, busy=False, last_up=0):
        return self.L.ota_guard_restart(now, last_up, pending, wifi, busy)

    def test_no_wifi_10_min_restarts(self):
        self.assertFalse(self.r(9 * MIN + 59000))
        self.assertTrue(self.r(10 * MIN))

    def test_wifi_up_with_the_mac_asleep_never(self):
        self.assertFalse(self.r(60 * MIN, wifi=True))   # an address is enough: the Mac isn't asked

    def test_busy_waits(self):
        self.assertFalse(self.r(12 * MIN, busy=True))
        self.assertTrue(self.r(13 * MIN))               # then, once it isn't

    def test_marked_good_never(self):
        self.assertFalse(self.r(600 * MIN, pending=False))

    def test_counts_from_the_last_time_up(self):
        self.assertFalse(self.r(15 * MIN, last_up=6 * MIN))
        self.assertTrue(self.r(16 * MIN, last_up=6 * MIN))

    def test_wired_into_ota(self):
        s = (FW / "ota.c").read_text()
        h = s[s.index("static void check_healthy"):s.index("void ota_boot_check")]
        self.assertIn("ota_guard_restart(now, 0, s_settling, false, live_busy() || talk_busy() || camplay_busy())", h)
        self.assertLess(h.index("ota_guard_restart("), h.index("esp_ota_mark_app_valid_cancel_rollback"))
        self.assertLess(h.index("use_log("), h.index("s_restart = true;"))
        self.assertIn('"ota_guard_logic.c"', (FW / "CMakeLists.txt").read_text())
        # Wi-Fi is held on for the whole wait, so the build gets all 10 minutes to join
        self.assertIn("ota_settling() && now_ms() < OTA_NO_WIFI_MS + 60000) want = true;", (FW / "main.c").read_text())


if __name__ == "__main__":
    unittest.main()
