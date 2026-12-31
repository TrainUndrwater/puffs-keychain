"""Why the power chip last switched on and off, one line at start; and the battery's voltage 5 s into a talk."""
import re, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
C = '''#include <stdlib.h>
#include "power_why_logic.h"
int main(int c, char **v) { char b[300]; power_why_words(b, sizeof(b), atoi(v[1]), atoi(v[2]), atoi(v[3])); puts(b); return 0; }'''


class Words(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.t = tempfile.TemporaryDirectory()
        p = Path(cls.t.name)
        (p / "t.c").write_text(C)
        subprocess.run(["cc", "-Wall", "-Werror", f"-I{FW}", str(p / "t.c"), "-o", str(p / "t")], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.t.cleanup()

    def say(self, on, off, mv=3950):
        return subprocess.run([f"{self.t.name}/t", str(on), str(off), str(mv)], check=True, capture_output=True, text=True).stdout.strip()

    def test_every_cause(self):
        on = ["button", "IRQ pin", "USB in", "battery charged up", "battery in", "always-on pin"]
        off = ["button held", "software", "power pin low", "system voltage low", "USB voltage high", "supply rail low", "supply rail high", "too hot"]
        for i, w in enumerate(on):
            self.assertEqual(self.say(1 << i, 2), f"power chip: on by {w}, off by software, battery 3950 mV")
        for i, w in enumerate(off):
            self.assertEqual(self.say(1, 1 << i), f"power chip: on by button, off by {w}, battery 3950 mV")

    def test_unknown_is_the_number(self):
        self.assertIn("on by 0x00, off by 0x00", self.say(0, 0))
        self.assertIn("on by 0x40,", self.say(0x40, 1))
        self.assertIn("on by button + 0x81,", self.say(0x81, 1))
        self.assertIn("on by not read, off by not read", self.say(-1, -1))

    def test_two_at_once_and_all(self):
        self.assertIn("off by button held + system voltage low,", self.say(1, 9))
        self.assertTrue(self.say(255, 255).endswith("battery 3950 mV"))   # every bit at once still fits


class Wired(unittest.TestCase):
    def test_only_read(self):
        p = (FW / "power.cpp").read_text()
        self.assertEqual(re.findall(r"\w+\([^;()]*XPOWERS_AXP2101_PWR(?:ON|OFF)_STATUS\)", p),
                         ["readRegister(XPOWERS_AXP2101_PWRON_STATUS)", "readRegister(XPOWERS_AXP2101_PWROFF_STATUS)"])
        b = p[p.index("void power_why("):]
        self.assertNotIn("write", b[:b.index("\n}")])
        self.assertIn("power_why_words(w, sizeof(w), on, off, power_batt_mv());", (FW / "main.c").read_text())

    def test_one_reading_a_talk_off_the_screen_task(self):
        c = (FW / "live.c").read_text()
        i = c.index("static void mem_look(void)")
        self.assertIn('use_log_keep("live power: battery %d mV, 5 s into the talk", power_batt_mv());', c[i:c.index("\n}", i)])
        self.assertEqual(c.count("power_batt_mv()"), 1)
        self.assertIn("s_volt_said = false;", c)


if __name__ == "__main__":
    unittest.main()
