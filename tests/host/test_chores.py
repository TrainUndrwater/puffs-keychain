"""31 Dec: what Puffs fetches for later waits until it has been still for 20 s, never in a talk, one after the other."""
import ctypes
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


class Chores(unittest.TestCase):
    def test_when(self):
        d = Path(tempfile.mkdtemp())
        (d / "app.h").write_text("#include <stdint.h>\nint64_t app_idle_ms(void);\n")
        (d / "talk.h").write_text("#include <stdbool.h>\nbool talk_busy(void);\n")
        (d / "live.h").write_text("#include <stdbool.h>\nbool live_busy(void);\n")
        (d / "nav.h").write_text("#include <stdbool.h>\nbool nav_still(void);\n")
        (d / "chores.c").write_text((FW / "chores.c").read_text())
        (d / "chores.h").write_text((FW / "chores.h").read_text())
        (d / "t.c").write_text('#include "app.h"\n#include "talk.h"\n#include "live.h"\n#include "nav.h"\nint idle, talk, live, moves;\nint64_t app_idle_ms(void) { return idle; }\n'
                               "bool talk_busy(void) { return talk; }\nbool live_busy(void) { return live; }\nbool nav_still(void) { return !moves; }\n")
        subprocess.run(["cc", "-shared", "-fPIC", "-Wall", "-Werror", "-o", str(d / "c.so"), str(d / "chores.c"), str(d / "t.c")], check=True)
        L = ctypes.CDLL(str(d / "c.so"))
        L.chore_begin.restype = ctypes.c_bool
        idle, talk, live, moves = (ctypes.c_int.in_dll(L, n) for n in ("idle", "talk", "live", "moves"))
        idle.value = 19999
        self.assertFalse(L.chore_begin())          # touched just now
        idle.value = 20000
        for v in (talk, live, moves):   # (a sheet that opened by itself moves with nothing touched)
            v.value = 1
            self.assertFalse(L.chore_begin())
            v.value = 0
        self.assertTrue(L.chore_begin())
        self.assertFalse(L.chore_begin())          # one after the other
        L.chore_end()
        self.assertTrue(L.chore_begin())
        L.chore_begin_after.restype = ctypes.c_bool
        idle.value = 5000                          # one that is waited for: sooner, by the same rules
        self.assertFalse(L.chore_begin_after(5000))
        L.chore_end()
        for v in (talk, live, moves):
            v.value = 1
            self.assertFalse(L.chore_begin_after(5000))
            v.value = 0
        self.assertFalse(L.chore_begin())
        self.assertTrue(L.chore_begin_after(5000))

    def test_the_events_map_is_waited_for_its_sign_in_is_not(self):
        s = (FW / "mapbox.c").read_text()
        t = s[s.index("void mapbox_tick(void)"):]
        t = t[:t.index("\n}\n")]
        self.assertIn("chore_begin_after(IDLE_MS)", t)
        self.assertRegex(t, r"due = s_kit_due = idle >= CHORE_STILL_MS && ")

    def test_every_one_asks_and_gives_it_back(self):
        for f, ends in (("sonos_find.c", 2), ("mailcal.c", 2), ("mycal.c", 2), ("mapbox.c", 3), ("live_kit.c", 2), ("ready_place.c", 2)):
            s = (FW / f).read_text()
            self.assertEqual(len(re.findall(r"\bchore_begin(?:_after)?\(", s)), 1, f)
            self.assertEqual(s.count("chore_end();"), ends, f)   # done, couldn't start (and nothing due after all)
            for m in re.finditer(r'"(?:sonoskit|mailkit|mycal|mapbox|myplace)", 8192[^;]*;', s):
                self.assertIn("!= pdPASS) {", m[0], f)


if __name__ == "__main__":
    unittest.main()
