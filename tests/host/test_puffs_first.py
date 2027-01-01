"""Every talk started by Puffs itself ("ownway 1", off until switched on; 31 Dec): who is asked for the session and when, what such a
talk gets that only one through the Mac had, and that nothing of it is there with the switch off."""
import ctypes as C
import calendar
import itertools
import json
import os
import pathlib
import re
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path[:0] = [str(ROOT / "companion")]
import puffs_live as live  # noqa: E402
read = lambda n: (FW / n).read_text()  # noqa: E731


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


def lib():
    so = pathlib.Path(tempfile.mkdtemp()) / "k.so"
    subprocess.run(["cc", "-shared", "-fPIC", "-Wall", "-Wextra", "-Werror", f"-I{FW}", "-o", str(so), str(FW / "live_kit_logic.c")], check=True)
    return C.CDLL(str(so))


# run_link() itself, to where it would write to the Mac: what it asks, in order (S: Puffs' own session, M: the Mac)
GLUE = r"""
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "live_kit_logic.h"
typedef void *esp_http_client_handle_t;
typedef struct { int x; } sync_seal_t;
typedef struct { void *sound, *up, *down, *event; } live_rtc_events_t;
enum { BA_NONE, BA_KEPT };
static atomic_bool s_stop, s_solo, s_mic_shut;
static int s_tries, s_ms_open, s_mac_waited, s_mux;
static int64_t s_t0, s_ms_offer, s_again_at;
static const char *s_mac_way;
static char s_why[160];
static char t_did[16];
static bool t_own, t_kit, t_away, t_off, t_asleep, t_sent, t_hang;
static int64_t t_now, t_took;
#define portENTER_CRITICAL(m) ((void)(m))
#define portEXIT_CRITICAL(m) ((void)(m))
static void did(const char *c) { strcat(t_did, c); }
static int64_t now_ms(void) { return t_now; }
static void why(const char *w) { if (!s_why[0]) snprintf(s_why, sizeof(s_why), "%s", w); }
static void use_log_keep(const char *f, ...) { (void)f; }
static bool live_rtc_open(const void *e) { (void)e; return true; }
static const char *live_rtc_offer(int ms) { (void)ms; return "offer"; }
static void mem_stage(const char *s) { (void)s; }
static bool live_kit_have(void) { return t_kit; }
static bool live_own_on(void) { return t_own; }
static bool sync_away(void) { return t_away; }
static bool mac_known_offline(void) { return t_off; }
static void unlinked_hang_up(void) {}
static void mac_call_unreached(void) {}
static const char *bridge_way_name(int w) { (void)w; return "kept address"; }
static const char *sync_bridge_url_call(int *w) { *w = t_asleep ? BA_NONE : BA_KEPT; return "x"; }
static void on_sound(void) {} static void on_up(void) {} static void on_down(void) {} static void on_event(void) {}
static bool s_solo_sent;
static bool run_solo(const char *o, int64_t b) { (void)o; (void)b; did("S"); atomic_store(&s_solo, true); s_solo_sent = t_sent; why("no memory"); if (t_hang) atomic_store(&s_stop, true); t_now += t_took; return false; }
"""
END = r"""
    did("M"); (void)seal; (void)c; (void)sdp; goto done;
done:
    return again;
}
int main(int n, char **v)
{
    (void)n;
    const char *f = v[1];
    t_own = f[0] == '1'; t_kit = f[1] == '1'; t_away = f[2] == '1'; t_off = f[3] == '1'; t_asleep = f[4] == '1'; t_sent = f[5] == '1'; t_hang = f[6] == '1';
    s_again_at = f[7] == '1'; t_took = f[8] == '1' ? 7000 : 300;
    run_link(NULL, 0);
    printf("%s,%d,%s", t_did, (int)atomic_load(&s_solo), s_why);
    return 0;
}
"""
KEYS = ("own", "kit", "away", "off", "asleep", "sent", "hang", "again", "slow")


def build(live):
    link = body(live, "static bool run_link(char *sdp, int64_t began)")
    gave = body(live, "static void own_gave_up(void)") if "own_gave_up(void)" in live else ""
    d = pathlib.Path(tempfile.mkdtemp())
    (d / "t.c").write_text(GLUE + gave + link[:link.index("    char url[176];")] + END)
    subprocess.run(["cc", "-std=gnu11", "-w", "-fsanitize=undefined", f"-I{FW}", "-o", str(d / "t"), str(d / "t.c"), str(FW / "live_kit_logic.c")], check=True)
    return lambda **k: tuple(subprocess.run([str(d / "t"), "".join("1" if k.get(x) else "0" for x in KEYS)], capture_output=True, text=True, check=True).stdout.split(","))


class WhoIsAsked(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.ask = staticmethod(build(read("live.c")))

    def test_off_nothing_is_different(self):
        # as the rules were before: straight on only when the Mac is known off, its name isn't there, or the same talk needs a new link
        for kit, away, off, asleep, sent, again in itertools.product((0, 1), repeat=6):
            did = self.ask(kit=kit, away=away, off=off, asleep=asleep, sent=sent, again=again)[0]
            self.assertEqual(did, "S" if kit and not away and (off or again or asleep) else "M", (kit, away, off, asleep, sent, again))

    def test_on_puffs_at_once_and_the_mac_not_asked(self):
        self.assertEqual(self.ask(own=1, kit=1, sent=1), ("S", "1", "no memory"))
        self.assertEqual(self.ask(own=1, kit=1, sent=1, off=1)[0], "S")

    def test_on_but_it_cannot_the_mac_takes_it(self):
        self.assertEqual(self.ask(own=1, kit=0)[0], "M")                 # no key here
        self.assertEqual(self.ask(own=1, kit=1, away=1)[0], "M")         # the key is home's
        self.assertEqual(self.ask(own=1, kit=1), ("SM", "0", ""))        # nothing was sent: once, and the Mac's talk has no reason of ours left

    def test_never_two_sessions(self):
        for how in (dict(sent=1), dict(hang=1), dict(off=1), dict(slow=1), dict(again=1)):
            self.assertEqual(self.ask(own=1, kit=1, **how)[0], "S", how)
        self.assertEqual(self.ask(own=1, kit=1, asleep=1)[0], "SS")      # nothing sent the first time, no Mac after all: as without the switch

    def test_sent_is_said_before_a_byte_goes(self):
        run = body(read("live.c"), "static bool run_solo(const char *offer, int64_t began)")
        self.assertLess(run.index("s_solo_sent = false;"), run.index("live_kit_take("))
        self.assertLess(run.index("s_solo_sent = true;\n    while (sent < n"), run.index("esp_http_client_write("))
        self.assertIn("{ s_solo_sent = true; why(MO_TALK_FULL); goto out; }", run)      # the month is used up: the Mac would say the same
        self.assertIn("if (len >= 0) s_solo_sent = !live_refused(status);", run)        # only an answer that says no
        l = lib()
        l.live_refused.restype = C.c_bool
        self.assertEqual([s for s in (200, 201, 400, 401, 403, 404, 408, 429, 500, 502, -1) if l.live_refused(s)], [400, 401, 403, 404])

NEW = ("LT_CLAUDE_JSON", "LT_ALERT_JSON", "live_own_facts(")


class WhatItGets(unittest.TestCase):
    def test_off_it_is_not_there(self):
        v, t = read("live.c"), read("live_tools.c")
        adds = body(v, "static void own_adds(cJSON *rs)")
        for x in NEW:
            self.assertEqual((v.count(x), adds.count(x)), (1, 1), x)
        self.assertEqual(v.count("own_adds("), 3)   # ...and "callsim", which only measures the list
        self.assertEqual(body(v, "static void sim_tools(void)").count("own_adds("), 1)
        self.assertIn('    if (live_own_on()) {\n        own_adds(', body(v, "static bool run_solo("))
        for x in ("LT_CLAUDE_TOOL", "LT_ALERT_TOOL"):
            self.assertEqual((t.count(x), t.count(f"live_own_on() && name && !strcmp(name, {x})")), (1, 1))
        for m in re.finditer(r"month_talk_full\(|own_gave_up\(\);", v):       # the rest of it: behind the switch too
            before = v[:m.start()].splitlines()[-4:]
            self.assertTrue(any("live_own_on()" in x or "live_own_back(own &&" in x for x in before), m[0])
        e = body(v, "static void on_event(const char *json, size_t n)")          # what its lookups cost, and no mail after the web: any talk of Puffs' own
        self.assertIn("    if (atomic_load(&s_solo)) {", e)
        self.assertIn("if (search) mailcal_strangers();", e)
        self.assertNotIn("live_own_on()", e)

    def test_the_macs_own_words_for_them(self):
        import puffs_live_memory as mem
        src = '#include <stdio.h>\n#include "live_tools_logic.h"\nint main(void) { puts(LT_CLAUDE_JSON); puts(LT_ALERT_JSON); puts(LT_CLAUDE_SAID); return 0; }\n'
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "j.c").write_text(src)
        subprocess.run(["cc", f"-I{FW}", "-o", str(d / "j"), str(d / "j.c")], check=True)
        claude, alert, said = subprocess.run([str(d / "j")], capture_output=True, text=True, check=True).stdout.splitlines()
        claude, alert = json.loads(claude), json.loads(alert)
        self.assertEqual((claude["name"], claude["description"]), (mem.CallTools.CLAUDE["name"], mem.CallTools.CLAUDE["description"]))
        self.assertIn(said, (ROOT / "companion/puffs_live_memory.py").read_text())
        self.assertIn(alert["name"], live.NOTE_TOOLS)
        for d in (claude, alert):
            self.assertEqual((d["type"], d["strict"], d["parameters"]), ("function", True, {"type": "object", "properties": {}, "required": [], "additionalProperties": False}))
        self.assertIn("LT_CLAUDE) { voices_ask_gpt(false);", read("live_tools.c"))
        self.assertIn("bool watch_done_said(", read("watch.h"))

    def test_the_day_the_time_and_the_town(self):
        l, tz = lib(), os.environ.get("TZ")
        l.live_own_facts.restype, l.live_own_facts.argtypes = C.c_size_t, [C.c_char_p, C.c_size_t, C.c_long, C.c_char_p]
        os.environ["TZ"] = "UTC"
        time.tzset()
        try:
            b, at = C.create_string_buffer(200), calendar.timegm((2030, 1, 5, 9, 7, 0))
            self.assertEqual(l.live_own_facts(b, 200, at, b""), len(b.value))
            self.assertEqual(b.value, b"As this talk began it was Saturday 05 January 2030, 09:07.")   # the Mac's own form of it
            self.assertGreater(l.live_own_facts(b, 200, at, b"Testville"), 0)
            self.assertIn(b"Home is in Testville: search near there", b.value)
            for bad in (b'Test"ville', b"x" * 60, b"a\nb"):
                l.live_own_facts(b, 200, at, bad)
                self.assertNotIn(b"Home", b.value)
            self.assertEqual((l.live_own_facts(b, 200, 1000, b"Testville"), b.value), (0, b""))      # no clock yet
            self.assertEqual((l.live_own_facts(b, 40, at, b""), b.value), (0, b""))
            self.assertLess(l.live_own_facts(b, 200, at, b"W" * 47), 200)
        finally:
            os.environ.pop("TZ") if tz is None else os.environ.__setitem__("TZ", tz)
            time.tzset()
        adds = body(read("live.c"), "static void own_adds(cJSON *rs)")
        self.assertIn("if (mynotes_ready() || mac_live_video()) live_kit_place(&home);", adds)            # where: only with their yes


if __name__ == "__main__":
    unittest.main()
