"""A switch on Puffs itself for every talk its own way, the Mac on or not (31 Dec).
Off until it is switched on."""
import ctypes as C
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path[:0] = [str(ROOT / "companion")]
import puffs_live as live  # noqa: E402

read = lambda n: (FW / n).read_text()  # noqa: E731


def macro(name, f):                                                   # a string macro's words
    t = re.search(rf"#define {name} \\?\n?((?:.*\\\n)*.*)", read(f))[1]
    return "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', t)).replace('\\"', '"')


class OwnWay(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "o.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=undefined", f"-I{FW}", "-o", str(so),
                        str(FW / "live_kit_logic.c"), str(FW / "live_logic.c"), "-lm"], check=True)
        cls.l = C.CDLL(str(so))

    def put(self, s):
        b = C.create_string_buffer(s.encode())
        self.l.live_own_words(b)
        return b.value.decode()

    def test_nothing_says_the_mac_is_off(self):
        said = {"the voice": live.solo_session()["instructions"], "the lookups": macro("LT_HINT", "live_tools_logic.h"), "mail": macro("MC_HINT", "mailcal_logic.h")}
        self.assertNotIn("Mac", macro("MN_HINT", "mynotes_logic.h"))  # notes: nothing waits for it any more
        for what, s in said.items():
            now = self.put(s)
            self.assertIn("Mac", s, what)
            self.assertNotIn("Mac", now, what)
            self.assertLess(len(now), len(s))
        every = self.put(" ".join(said.values()))                     # all of it in one string, as it is sent
        self.assertNotIn("Mac", every)
        self.assertGreaterEqual(every.lower().count("in this talk"), 3)
        self.assertEqual(self.put("Nothing of it."), "Nothing of it.")

    def test_off_until_switched_on_and_never_a_lost_talk(self):
        k, v, y = read("live_kit.c"), read("live.c"), read("sync.c")
        self.assertIn("uint8_t own = 0;", k)
        self.assertIn("atomic_store(&s_own, own == 1);", k)
        self.assertEqual(len(re.findall(r"live_own_set\(", "".join(p.read_text() for p in FW.glob("*.c")))), 2)      # one command, and nothing else, turns it on
        self.assertIn('live_own_set(what[7] == \'1\');', y)
        self.assertLess(y.index('"ownway 1"'), y.index("owner_guard_refuse(what)) return"))                          # a setting, no test step
        self.assertNotIn("live_own", read("nav.c"))                                                                    # no row on the screen
        self.assertIn("own_save();", k[k.index("void live_kit_tick(void)"):][:80])                                     # written by the main loop
        self.assertIn("live_own_way(live_own_on(), kit, sync_away())", v)
        self.assertIn('own ? "own way" : s_again_at ? "the same talk" : "known away"', v)                       # the log tells them apart

    # ---- OpenAI's door: its certificates gone through ahead
    def test_when_the_door_is_made_ready(self):
        due = self.l.live_door_due
        due.restype = C.c_bool
        h = 3600
        self.assertTrue(due(True, True, False, -1, -1))
        self.assertFalse(due(False, True, False, -1, -1))                        # no key here: no talk by itself
        self.assertFalse(due(True, False, False, -1, -1))
        self.assertFalse(due(True, True, True, 11 * h, 11 * h))
        self.assertTrue(due(True, True, True, 12 * h, 12 * h))
        self.assertFalse(due(True, True, False, -1, 60))                         # it failed: in half an hour
        self.assertTrue(due(True, True, False, -1, 1800))

    def test_what_is_kept_of_it(self):
        v = read("live.c")
        give = v[v.index("static void door_give("):][:600]
        self.assertLess(give.index("esp_http_client_close(c)"), give.index("atomic_exchange(&s_door, c)"))             # no line stays open
        self.assertLess(give.index('delete_header(c, "Authorization")'), give.index("atomic_exchange(&s_door, c)"))    # nor the key in it
        task = v[v.index("static void door_task("):v.index("void live_door_tick(")]
        self.assertNotIn("key", task.split("\n", 1)[1])
        self.assertIn("HTTP_METHOD_HEAD", task)
        self.assertEqual(v.count("atomic_exchange(&s_door, NULL)"), 1)
        self.assertIn("if (!opened && known", v)                                 # what is kept being no use never costs a talk
        self.assertIn("CONFIG_ESP_TLS_CLIENT_SESSION_TICKETS=y", (ROOT / "firmware/sdkconfig.defaults").read_text())
        self.assertIn("--wrap=esp_tls_get_client_session", (FW / "CMakeLists.txt").read_text())


if __name__ == "__main__":
    unittest.main()
