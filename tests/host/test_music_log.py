"""Music's own lines in battery.log (29 Dec): what happened to the saved groups, the rooms and Recent, and what went
wrong, with repeats held back and never a name. The real music_log.c and groups_take run here on a made-up clock."""
import ctypes
import pathlib
import re
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware/main"
SIM = ROOT / "tests/host/speakers_sim"
read = lambda f: (FW / f).read_text()  # noqa: E731
MIN = 60 * 1000

PART = r"""
#include "shim.h"
#include <stdarg.h>
#include <unistd.h>
#include "sonos_rooms_logic.h"
#include "music_log.h"
#undef STORAGE_ROOT
static char root[200], out[1 << 16];
static int64_t ms;
static bool card = true;
int64_t esp_timer_get_time(void) { return ms * 1000; }
bool storage_ready(void) { return card; }
void use_log(const char *f, ...) { size_t k = strlen(out); va_list a; va_start(a, f); vsnprintf(out + k, sizeof(out) - k, f, a); va_end(a); strcat(out, "\n"); }
void at(int64_t t) { ms = t; }
void has_card(bool y) { card = y; }
const char *took(void) { static char b[1 << 16]; strcpy(b, out); out[0] = 0; return b; }
void say(const char *s) { music_log("%s", s); }
typedef struct { const char *valuestring; } cj;
#define cJSON cj
#define cJSON_IsString(g) ((g) && (g)->valuestring)
#define JS(j, k) (j)
"""


class Lines(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        d = self.d = pathlib.Path(self.tmp.name)
        for h in "esp_attr esp_log esp_timer use_log freertos/FreeRTOS".split():
            (d / h).parent.mkdir(exist_ok=True)
            (d / f"{h}.h").write_text('#include "shim.h"\n')
        m = read("music.c")
        part = m[m.index("static char s_groups[SR_GROUPS_MAX];"):m.index("// The room music starts in first (first_room.h)")]
        (d / "part.c").write_text(PART + f'#define STORAGE_ROOT "{d}"\n#define GROUPS_PATH "{d}/groups.txt"\n' + part +
                                  "void take_first(const char *g) { cj j = { g }; ask_first_take(&j); }\nconst char *first(void) { return ask_first(); }\n"
                                  "void restart(void) { s_first_read = s_first_known = false; s_first[0] = 0; }\n"
                                  "void take(const char *g, bool answered) { cj j = { g }; groups_take(answered ? &j : NULL); }\n")
        (d / "puffs").mkdir()
        so = d / "l.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-g", "-fsanitize=undefined", "-fno-sanitize-recover=all", "-Wall", "-Wextra", "-Werror",
                        "-Wno-unused-function", "-Wno-unused-variable", "-Wno-format-truncation", "-Wno-unknown-warning-option", "-I", str(d), "-I", str(SIM), "-I", str(FW), "-o", str(so),
                        str(d / "part.c"), str(FW / "music_log.c"), str(FW / "sonos_rooms_logic.c"), str(FW / "music_logic.c"), "-lm"], check=True)
        self.c = ctypes.CDLL(str(so))
        self.c.took.restype = ctypes.c_char_p
        self.c.at.argtypes = [ctypes.c_int64]
        self.c.take.argtypes = [ctypes.c_char_p, ctypes.c_bool]

    def said(self):
        return self.c.took().decode().splitlines()

    def test_a_repeat_waits_ten_minutes_and_is_counted(self):
        for i in range(200):                                    # the speakers off, a look every 3 s
            self.c.at(i * 3000)
            self.c.say(b"speaker: GetTransportInfo no answer, %d ms" % (2500 + i))
        self.assertEqual(self.said(), ["music: speaker: GetTransportInfo no answer, 2500 ms"])
        self.c.at(10 * MIN)
        self.c.say(b"speaker: GetTransportInfo no answer, 2501 ms")
        self.assertEqual(self.said(), ["music: speaker: GetTransportInfo no answer, 2501 ms (+199 alike)"])

    def test_another_code_is_another_line(self):
        for c in (b"701", b"800", b"701"):
            self.c.say(b"Play: a speaker said no (UPnP %s)" % c)
        self.assertEqual(len(self.said()), 2)

    def test_a_flood_of_different_lines_stops_at_twenty(self):
        for i in range(500):
            self.c.at(i * 100)
            self.c.say(b"kind %d" % i)
        self.assertEqual(len(self.said()), 20)
        self.c.at(11 * MIN)
        self.c.say(b"later")
        self.assertEqual(self.said(), ["music: later (+480 others)"])

    def test_rooms_to_ask_about_first_outlast_a_restart(self):
        import ctypes
        c = self.c
        c.first.restype = c.took.restype = ctypes.c_char_p
        self.assertIsNone(c.first())                         # never had: not known, so no group starts by itself
        c.take_first(None)
        self.assertIsNone(c.first())
        for line in (b"Den|Loft", b"", b"Den"):              # none is an answer too
            c.take_first(line)
            c.restart()
            self.assertEqual(c.first(), line)
        self.assertNotIn(b"Den", c.took())
        c.take_first(None)                                   # an older bridge, or not set: what Puffs has stays
        self.assertEqual(c.first(), b"Den")
        (self.d / "puffs/music_ask_first.txt").write_text("De")   # half a line: not known
        c.restart()
        self.assertIsNone(c.first())

    def test_saved_groups(self):
        self.c.take(None, False)
        self.c.take(None, True)
        self.assertEqual(self.said(), ["music: saved groups: not copied (no answer from the Mac), 0 on Puffs",
                                       "music: saved groups: not copied (no list in the answer), 0 on Puffs"])
        two = b"upper!Cinema\nwork=Den|Attic"
        self.c.take(two, True)
        self.assertEqual(self.said(), ["music: saved groups: 2 copied from the Mac"])
        self.assertEqual((self.d / "groups.txt").read_bytes(), two)
        self.c.take(two, True)
        self.c.take(two, True)
        self.assertEqual(self.said(), ["music: saved groups: 2 on the Mac, already on Puffs"])

    def test_a_card_that_would_not_take_them_is_tried_again(self):
        (self.d / "groups.txt.new").mkdir()
        self.c.take(b"upper!Cinema", True)
        self.assertIn("not copied (the card didn't take them), 1 until the next restart", self.said()[0])
        (self.d / "groups.txt.new").rmdir()
        self.c.take(b"upper!Cinema", True)
        self.assertEqual(self.said(), ["music: saved groups: 1 copied from the Mac"])
        self.assertTrue((self.d / "groups.txt").exists())

    def test_three_tries_and_no_more_till_a_restart(self):
        (self.d / "groups.txt.new").mkdir()
        for _ in range(3):
            self.c.take(b"upper!Cinema", True)
        self.said()
        (self.d / "groups.txt.new").rmdir()
        self.c.take(b"upper!Cinema", True)
        self.assertEqual(self.said(), ["music: saved groups: 1 on the Mac, only till a restart: the card didn't take them"])
        self.assertFalse((self.d / "groups.txt").exists())


class InTheBuild(unittest.TestCase):
    def test_wired_and_no_names(self):
        self.assertIn('"music_log.c"', read("CMakeLists.txt"))
        m, sd = read("music.c"), read("sonos_direct.c")
        for have in ("groups_take(lj);", 'use_log("music: rooms: %d asked for: ', 'use_log("music: Recent: noted on Puffs");', "why = sd_enqueued_why();"):
            self.assertIn(have, m)
        lines = re.findall(r'(?:music_log|use_log)\(("(?:music: )?.*?)\);', m + sd, re.S)
        self.assertGreater(len(lines), 20)
        for ln in re.findall(r"music_log\([^;]*;", m + sd) + re.findall(r'use_log\("music: [^;]*;', m):
            self.assertNotRegex(re.sub(r'"[^"]*"', "", ln), r"->name|->title|\bid\b|uuid|\burl\b|\buri\b|\bip\b|s_want|where|s_room|j\.v|token", ln)


if __name__ == "__main__":
    unittest.main()
