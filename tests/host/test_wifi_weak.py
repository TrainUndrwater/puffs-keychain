"""'Weak Wi-Fi' in the capsule on home (wifi_weak_logic.c): held against flicker, hysteresis, priority; and that
main.c shows it quietly (no click, no buzz), only awake on Wi-Fi."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
# reads "rssi,on,ms" per argument; prints one 0/1 per reading (the held state)
MAIN = r'''
#include "wifi_weak_logic.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int c, char **v)
{
    if (!strcmp(v[1], "pill")) {   // weak?, other, mac
        wifi_weak_t w = { .weak = v[2][0] == '1' };
        printf("%d\n", wifi_weak_pill(&w, v[3][0] == '1', v[4][0] == '1'));
        return 0;
    }
    wifi_weak_t w = { 0 };
    for (int i = 1; i < c; i++) {
        int r, on; long long t;
        sscanf(v[i], "%d,%d,%lld", &r, &on, &t);
        putchar('0' + wifi_weak_feed(&w, r, on, t));
    }
    putchar('\n');
}
'''


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.t = tempfile.TemporaryDirectory()
        (Path(cls.t.name) / "m.c").write_text(MAIN)
        subprocess.run(["cc", "-Wall", "-Werror", "-fsanitize=address,undefined", f"-I{FW}", f"{cls.t.name}/m.c",
                        str(FW / "wifi_weak_logic.c"), "-o", f"{cls.t.name}/m"], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.t.cleanup()

    def feed(self, readings, every=10000, on=1):
        args = [f"{r},{on},{i * every}" for i, r in enumerate(readings)]
        return subprocess.run([f"{self.t.name}/m", *args], check=True, capture_output=True, text=True).stdout.strip()

    def test_weak_needs_a_held_run(self):
        # every 10 s: 3 readings span only 20 s, so the 4th (30 s) turns it on
        self.assertEqual(self.feed([-85, -85, -85, -85]), "0001")
        self.assertEqual(self.feed([-82, -83, -82, -90, -88]), "00011")   # -82 counts as weak
        # 3 readings 30 s apart is enough
        self.assertEqual(self.feed([-85, -85, -85], every=15000), "001")

    def test_one_good_reading_breaks_the_run(self):
        self.assertEqual(self.feed([-85, -85, -85, -81, -85, -85, -85]), "0000000")
        self.assertEqual(self.feed([-89, -75, -89, -75, -89, -75, -89, -75]), "00000000")   # flicker: never on

    def test_hysteresis(self):
        on = [-85] * 4
        # between -82 and -78 it stays weak, and the -79/-80 readings don't count towards clearing
        self.assertEqual(self.feed(on + [-80, -79, -80, -81]), "0001" + "1111")
        self.assertEqual(self.feed(on + [-78, -80, -78]), "0001" + "111")   # two in a row at -78 or better
        self.assertEqual(self.feed(on + [-78, -77]), "0001" + "10")
        self.assertEqual(self.feed(on + [-70, -85, -70, -70]), "0001" + "1110")   # a dip in between restarts the count

    def test_off_wifi_or_asleep_never_shows_and_starts_again(self):
        self.assertEqual(self.feed([-85] * 6, on=0), "000000")
        self.assertEqual(self.feed([-85, -85, -85, -85, 0, -85, -85, -85, -85]), "000100001")   # 0: no reading
        args = [f"{r},{o},{i * 10000}" for i, (r, o) in enumerate([(-85, 1)] * 4 + [(-85, 0)] + [(-85, 1)] * 2)]
        out = subprocess.run([f"{self.t.name}/m", *args], check=True, capture_output=True, text=True).stdout.strip()
        self.assertEqual(out, "0001000")

    def test_priority(self):
        go = lambda *a: subprocess.run([f"{self.t.name}/m", "pill", *a], check=True, capture_output=True, text=True).stdout.strip()
        self.assertEqual(go("1", "0", "0"), "1")
        self.assertEqual(go("1", "1", "0"), "0")   # another message, an ask or a call wins
        self.assertEqual(go("1", "0", "1"), "0")   # the Mac unreachable wins
        self.assertEqual(go("0", "0", "0"), "0")


class Wired(unittest.TestCase):
    def test_main_shows_it_quietly_and_yields(self):
        src = (FW / "main.c").read_text()
        i = src.index("static wifi_weak_t ww;")
        blk = src[i:i + 1400]
        self.assertIn("sync_connected() && s_screen == SCREEN_AWAKE", blk)
        self.assertIn("avatar_set_status_quiet(WIFI_WEAK_TEXT)", blk)
        self.assertIn("mac_known_offline()", blk)
        for k in ("status_until", "talk != TALK_IDLE", "live_busy()"):
            self.assertIn(k, blk)
        self.assertNotRegex(blk, r"haptic|buzz\(|audio_\w*cue|ui_micro")
        self.assertIn("ww_shown && !other", blk)   # never hides someone else's message
        self.assertIn('"wifi_weak_logic.c"', (FW / "CMakeLists.txt").read_text())

    def test_quiet_capsule_has_no_click(self):
        av = (FW / "avatar.c").read_text()
        q = av[av.index("void avatar_set_status_quiet("):]
        q = q[:q.index("\n}\n")]
        self.assertIn("s_status_quiet = true;\n    avatar_set_status(text);\n    s_status_quiet = false;", q)
        s = av[av.index("void avatar_set_status(const char *text)"):]
        s = s[:s.index("\n}\n")]
        self.assertRegex(s, r"if \(!s_status_quiet && .*\n\s*ui_micro_text_tick")

    def test_text_splits_into_the_capsule(self):
        h = (FW / "wifi_weak_logic.h").read_text()
        t = re.search(r'#define WIFI_WEAK_TEXT "([^"]+)"', h).group(1)
        self.assertTrue(t.startswith("Weak Wi-Fi. "))   # title "Weak Wi-Fi", grey line under it; Wi-Fi icon (status_icon)


if __name__ == "__main__":
    unittest.main()
