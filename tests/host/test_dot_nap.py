"""20 Dec 8:36 AM (owner): in the green dot the processor only watches the accelerometer and comes up
every 5 minutes for Wi-Fi, and a pick-up still wakes it. The dot light-sleeps in 2 s naps; a pick-up
(IMU INT2), a touch or the rest button ends a nap at once."""
import ctypes, pathlib, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


class DotNap(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "d.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(FW / "dot_nap_logic.c")], check=True)
        f = ctypes.CDLL(str(so)).dot_nap_ok
        f.argtypes = [ctypes.c_bool, ctypes.c_bool, ctypes.c_int64, ctypes.c_bool, ctypes.c_bool, ctypes.c_bool,
                      ctypes.c_bool, ctypes.c_int]
        f.restype = ctypes.c_bool
        cls.f = f

    def ok(self, **kw):
        a = dict(dot=True, batt=True, ms=5000, wifi=False, ota=False, idle=True, ble_off=True, touch=60000)
        a.update(kw)
        return self.f(a["dot"], a["batt"], a["ms"], a["wifi"], a["ota"], a["idle"], a["ble_off"], a["touch"])

    def test_DotOnBatteryNaps(self):
        self.assertTrue(self.ok())

    def test_NeverNapsOutsideTheDotOrOnTheCharger(self):
        self.assertFalse(self.ok(dot=False))          # home and the Z's stay as they are
        self.assertFalse(self.ok(batt=False))         # on the charger: never
        self.assertFalse(self.ok(ms=500))             # the dot's frame reaches the panel first

    def test_WifiAndBusyKeepItUp(self):
        self.assertFalse(self.ok(wifi=True))          # the 5-minute camera check window
        self.assertFalse(self.ok(ota=True))           # a build coming in over Wi-Fi
        self.assertFalse(self.ok(idle=False))         # talk, speech, a buzz, a reply...
        self.assertFalse(self.ok(ble_off=False))
        self.assertFalse(self.ok(touch=200))          # just touched

    def test_WiredIn(self):
        m = (FW / "main.c").read_text()
        self.assertIn("nap_wake_t w = pwrsleep_nap(DOT_NAP_MS);", m)
        self.assertIn("bsp_display_lock(0) == ESP_OK", m)   # no frame in flight while it sleeps
        self.assertIn("ble %s psram %u pblk %u nap %u", m)   # battery.log: share of each minute asleep
        s = (FW / "pwrsleep.c").read_text()
        # wakes: rest button (GPIO0 low), touch (INT low), pick-up (IMU INT2 high), and the timer
        self.assertIn("{ PIN_BOOT, PIN_TOUCH, PIN_IMU }", s)
        self.assertIn("{ GPIO_INTR_LOW_LEVEL, GPIO_INTR_LOW_LEVEL, GPIO_INTR_HIGH_LEVEL }", s)
        self.assertIn("esp_sleep_enable_gpio_wakeup();", s)
        self.assertIn("motion_kick();", s)                  # the pick-up's edge came while asleep: look now
        self.assertIn("esp_sleep_enable_gpio_switch(false);", s)   # the panel's lines stay driven under the dot
        self.assertIn("esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);", s)   # deep sleep arms its own
        self.assertIn('"dot_nap_logic.c"', (FW / "CMakeLists.txt").read_text())
        self.assertIn("void motion_kick(void)", (FW / "motion.c").read_text())


if __name__ == "__main__":
    unittest.main()
