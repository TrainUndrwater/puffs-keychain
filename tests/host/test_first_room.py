"""The room music starts in first is Puffs' own setting (31 Dec): the real first_room.c, first_logic.c and music.c's part of it, on a
made-up flash, card, clock and Mac. Made-up rooms; no speaker, no network. How music then starts: test_start_on.py."""
import ctypes
import json
import pathlib
import re
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware/main"
read = lambda f: (FW / f).read_text()  # noqa: E731

SHIM = r"""
#include <stdarg.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "first_room.h"
#include "first_logic.h"
#define EXT_RAM_BSS_ATTR
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(m) (void)(m)
#define portEXIT_CRITICAL(m) (void)(m)
#define pdMS_TO_TICKS(x) (x)
static int64_t T = 1000; static char out[1 << 16];
int64_t esp_timer_get_time(void) { return T * 1000; }
void use_log(const char *f, ...) { size_t k = strlen(out); va_list a; va_start(a, f); vsnprintf(out + k, sizeof(out) - k, f, a); va_end(a); strcat(out, "\n"); }
#define music_log(...) use_log("music: " __VA_ARGS__)
const char *said(void) { static char b[1 << 16]; strcpy(b, out); out[0] = 0; return b; }
// flash
typedef int nvs_handle_t, esp_err_t;
enum { ESP_OK, NVS_READONLY = 0, NVS_READWRITE, LV_RESULT_OK = 0, ESP_ERR_NVS_NOT_FOUND = 0x1102 };
static char flash[64]; static bool has; int bad, writes, unread; static char part[64];
static int nvs_open(const char *n, int m, int *h) { (void)n; (void)h; return unread ? 0x1105 : m == NVS_READONLY && !has ? ESP_ERR_NVS_NOT_FOUND : 0; }
static void nvs_close(int h) { (void)h; }
static int nvs_get_str(int h, const char *k, char *v, size_t *l) { (void)h; (void)k; if (!has) return ESP_ERR_NVS_NOT_FOUND; snprintf(v, *l, "%s", flash); return 0; }
static int nvs_set_str(int h, const char *k, const char *v) { (void)h; (void)k; writes++; if (bad) { bad--; return 0x1105; } strcpy(part, v); return 0; }
static int nvs_commit(int h) { (void)h; strcpy(flash, part); has = true; return 0; }
static void (*later)(void *); static int lv_async_call(void (*f)(void *), void *u) { (void)u; later = f; return LV_RESULT_OK; }
static void pwrsleep_light_poke(void) {}
int moving;
static void turn(void) { if (!moving && first_room_due()) first_room_save(); if (later) { void (*f)(void *) = later; later = 0; f(0); } }   // the main loop, then LVGL's task
static void vTaskDelay(int ms) { T += ms; turn(); }
void pass(int ms) { while (ms > 0) { vTaskDelay(50); ms -= 50; } }
static char rooms[256] = "Den|Loft|Bunk Room";
void has_rooms(const char *r) { strcpy(rooms, r); }
int music_room_names(char *o, size_t n, int wait) { (void)wait; snprintf(o, n, "%s", rooms); return *rooms != 0; }
// the speakers' side and the Mac
#define SP_MAX_ZONES 16
static char on[48]; void sd_start_on(const char *n) { snprintf(on, sizeof(on), "%s", n); } static const char *sd_first_name(void) { return on; }
const char *starts_on(void) { return on; }
static int sd_names(const char **z, int max) { static char b[256]; int n = 0; strcpy(b, rooms); for (char *p = strtok(b, "|"); p && n < max; p = strtok(0, "|")) z[n++] = p; return n; }
int mac = 1, posts; static char body_[128]; const char *posted(void) { return body_; }
static bool mac_online(void) { return mac == 1 || mac == 2; } static bool mac_known_offline(void) { return !mac; }   // 2: an older bridge
static int watch_post(const char *p, const char *b, char *o, int c, int t) { (void)o; (void)c; (void)t; posts++; if (strcmp(p, "/music/first")) abort(); strcpy(body_, b); return mac == 1 ? 12 : -1; }
typedef struct { char s[160]; } cJSON;
static cJSON *cJSON_CreateObject(void) { return calloc(1, sizeof(cJSON)); }
static void cJSON_AddStringToObject(cJSON *j, const char *k, const char *v) { snprintf(j->s, sizeof(j->s), "{\"%s\":\"%s\"}", k, v); }
static char *cJSON_PrintUnformatted(cJSON *j) { return strdup(j->s); }
static void cJSON_Delete(cJSON *j) { free(j); } static void cJSON_free(void *p) { free(p); }
static bool storage_ready(void) { return true; }
"""
DRIVE = r"""
static bool card_read;
void worker(void) { if (!card_read) card_read = first_from_card(); first_apply(); first_gone(); first_tell(); }
void restart(bool load) { s_name[0] = on[0] = 0; s_asked = s_kept = 1; s_failed = 0; s_known = s_set = s_never = s_queued = false; s_fails = 0; s_next = 0; later = 0; card_read = false; if (load) first_room_load(); }
int set(const char *n) { return first_room_set(n, "by voice", 3000); }
const char *cmd(const char *w, int *kept) { bool k; const char *no = first_room_cmd(w, &k); *kept = k; return no; }
const char *tool(const char *a, const char *r) { static char t[1000]; first_room_tool(a, r, t, sizeof(t)); return t; }
"""
KEPT, LATER, NOT_KEPT, NO_SUCH, NO_ROOMS = range(5)


class Base(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        d = self.d = pathlib.Path(t.name)
        (d / "puffs").mkdir()
        m = read("music.c")
        a = m.index("static bool first_from_card(void)")
        src = SHIM + re.sub(r"#include [^\n]*\n|static int64_t now_ms\(void\)[^\n]*\n", "", read("first_room.c")).replace("static void save(", "static int64_t now_ms(void);\nstatic void save(", 1)
        src = src.replace("static atomic_llong s_next; ", "static int64_t now_ms(void) { return T; }\nstatic atomic_llong s_next; ")
        src += f'#define START_ON_PATH "{d}/puffs/music_start_on.txt"\n' + m[a:m.index("static bool parse_summary(const char *buf)")] + DRIVE
        (d / "p.c").write_text(src)
        subprocess.run(["cc", "-shared", "-fPIC", "-g", "-fsanitize=undefined", "-fno-sanitize-recover=all", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function", "-Wno-format-truncation",
                        "-Wno-unknown-warning-option", "-I", str(FW), "-o", str(d / "p.so"), str(d / "p.c"), str(FW / "first_logic.c")], check=True)
        c = self.c = ctypes.CDLL(str(d / "p.so"))
        for f in ("said", "starts_on", "posted", "cmd", "tool"):
            getattr(c, f).restype = ctypes.c_char_p
        c.restart.argtypes = [ctypes.c_bool]
        c.fr_find.restype = c.fr_name_ok.restype = ctypes.c_bool
        c.fr_route.restype = ctypes.c_char
        c.fr_route.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_size_t]
        c.fr_find.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_size_t]
        c.restart(True)
        self.log = ""

    def tearDown(self):
        self.said()
        self.assertNotRegex(self.log, r"(?i)den\b|loft|bunk|attic")   # never a name

    def said(self):
        s = self.c.said().decode()
        self.log += s
        return s

    def on(self):
        self.c.worker()
        return self.c.starts_on().decode()

    def var(self, name, v=None):
        x = ctypes.c_int.in_dll(self.c, name)
        if v is not None:
            x.value = v
        return x.value


class Kept(Base):
    def test_over_a_restart(self):
        self.assertIn("loaded from Puffs: none", self.said())
        for name in ("Loft", "", "Den"):
            self.assertEqual(self.c.set(name.encode()), KEPT)
            self.assertEqual(self.on(), name)
            self.assertIn(f"first room: {'set on Puffs' if name else 'none any more'} (by voice), kept", self.said())
            self.c.restart(True)
            self.assertIn("loaded from Puffs: " + ("yes" if name else "none"), self.said())
            self.assertEqual(self.on(), name)
        n = self.var("writes")
        self.assertEqual((self.c.set(b"Den"), self.var("writes")), (KEPT, n))     # as it was: nothing written

    def test_a_failed_save(self):
        self.var("bad", 2)
        self.assertIn("couldn't be saved", self.c.tool(b"set", b"den").decode())
        self.assertIn("not kept (4357), tried again in 5 s", self.said())
        self.assertEqual(self.on(), "Den")                                        # in use all the same
        self.assertEqual(self.c.set(b"Den"), NOT_KEPT)                            # the same again: written again at once
        self.assertEqual(self.var("writes"), 2)
        self.c.pass_ = getattr(self.c, "pass")
        self.c.pass_(29000)
        self.assertEqual(self.var("writes"), 2)
        self.c.pass_(2000)                                                        # by itself
        self.assertIn("set on Puffs (by voice), kept", self.said())
        self.c.restart(True)
        self.assertEqual(self.on(), "Den")
        self.var("bad", 1)
        kept = ctypes.c_int()
        self.assertEqual((self.c.cmd(b"Loft", ctypes.byref(kept)), kept.value), (None, 0))

    def test_not_while_something_moves(self):
        self.var("moving", 1)
        self.assertEqual((self.c.set(b"Den"), self.var("writes")), (LATER, 0))
        self.var("moving", 0)
        getattr(self.c, "pass")(100)
        self.assertEqual(self.var("writes"), 1)

    def test_set_before_it_was_loaded(self):
        self.c.set(b"Den")
        self.c.restart(False)
        self.c.set(b"Loft")
        self.c.first_room_load()
        self.assertEqual(self.on(), "Loft")

    def test_the_old_file_once(self):
        f = self.d / "puffs/music_start_on.txt"
        f.write_text("Den\n")
        self.on()
        getattr(self.c, "pass")(200)
        self.assertEqual((self.on(), f.exists()), ("Den", False))
        self.c.set(b"")
        for text in ("Den\n", "De", ""):                                          # one that comes back, or half a line
            f.write_text(text)
            self.c.restart(True)
            self.assertEqual((self.on(), self.on(), f.exists()), ("", "", False))

    def test_unreadable_is_not_none(self):
        self.var("unread", 1)
        self.c.restart(True)
        self.assertIn("not readable", self.said())
        self.on()
        self.assertEqual(self.var("posts"), 0)                                    # the Mac keeps what it has
        self.assertIn("couldn't read", self.c.tool(b"none", b"den").decode())

    def test_the_old_file_stays_till_flash_can_be_read(self):
        f = self.d / "puffs/music_start_on.txt"
        f.write_text("Den\n")
        self.var("unread", 1)
        self.c.restart(True)
        self.assertEqual((self.on(), self.on(), f.exists()), ("", "", True))
        self.var("unread", 0)
        self.c.restart(True)
        self.on()
        getattr(self.c, "pass")(200)
        self.assertEqual((self.on(), f.exists()), ("Den", False))
        self.var("unread", 1)                                                     # set by hand meanwhile: that one stays
        f.write_text("Den\n")
        self.c.restart(True)
        self.on()
        self.var("unread", 0)
        self.c.set(b"Loft")
        self.assertEqual((self.on(), f.exists()), ("Loft", False))


class Rooms(Base):
    def test_checked_against_the_rooms(self):
        kept = ctypes.c_int()
        for said, name in (("den", "Den"), ("the LOFT", "Loft"), ("bunk room", "Bunk Room")):
            self.assertIsNone(self.c.cmd(said.encode(), ctypes.byref(kept)))
            self.assertEqual(self.on(), name)
        for bad in ("Attic", "Den|Loft", "De\nn", "x" * 47, "", "de", "den and loft"):
            self.assertEqual(self.c.cmd(bad.encode(), ctypes.byref(kept)), b"no such room", bad)
        self.assertEqual(self.c.set(b"Den|Loft"), NO_SUCH)
        self.assertEqual(self.on(), "Bunk Room")
        self.assertIn("The rooms are: Den;Loft;Bunk Room.", self.c.tool(b"set", b"attic").decode())
        self.c.has_rooms(b"")
        self.assertEqual(self.c.cmd(b"Den", ctypes.byref(kept)), b"no rooms known yet, try again")
        self.assertIn("hasn't found the Sonos rooms yet", self.c.tool(b"set", b"den").decode())
        self.assertIsNone(self.c.cmd(b"none", ctypes.byref(kept)))
        self.assertEqual(self.on(), "")
        self.assertIn("remote: firstroom ...\n", self.said())
        for name, ok in (("x" * 46, True), ("x" * 47, False), ("a|b", False), ("a\nb", False), ("", False), ("Caf\u00e9", True)):
            self.assertEqual(self.c.fr_name_ok(name.encode()), ok, name)
        o = ctypes.create_string_buffer(47)
        self.assertTrue(self.c.fr_find("The Den|Kid\u2019s Room".encode(), b"kid's room", o, 47))
        self.assertEqual(o.value.decode(), "Kid\u2019s Room")

    def test_one_that_is_gone_is_said_once(self):
        self.c.set(b"Den")
        self.on()
        self.said()
        self.c.has_rooms(b"Loft|Attic")
        for _ in range(5):
            self.on()
        self.assertEqual(self.said(), "music: first room: not among the rooms now, music starts as without it\n")

    def test_what_is_said(self):
        self.assertIn("No fixed room", self.c.tool(b"which", b"").decode())
        self.assertIn("whenever Den is one of the rooms", self.c.tool(b"set", b"the den").decode())
        self.assertIn("Music starts in Den first", self.c.tool(b"which", b"").decode())
        self.assertIn("no fixed room any more", self.c.tool(b"none", b"").decode())
        self.assertIn("which room", self.c.tool(b"set", b"").decode())

    def test_which_when_it_is_gone(self):
        self.c.set(b"Den")
        for there in (b"Loft|Attic", b"The Den|Loft"):
            self.c.has_rooms(there)
            t = self.c.tool(b"which", b"").decode()
            self.assertIn("set to Den, but Puffs can't find that room now", t)
            self.assertIn("music starts as if no room was set", t)
        for there in (b"DEN|Loft", b""):                                          # (no rooms seen yet: nothing to say about it)
            self.c.has_rooms(there)
            self.assertIn("Music starts in Den first", self.c.tool(b"which", b"").decode())

    def test_none_with_another_room_named(self):
        self.assertIn("no fixed room is set", self.c.tool(b"none", b"attic").decode())
        self.c.set(b"Den")
        for other in ("attic", "Loft", "den and loft", "lights"):
            t = self.c.tool(b"none", other.encode()).decode()
            self.assertIn("Nothing changed: the room music starts in first is Den", t)
            self.assertEqual(self.on(), "Den")
        self.assertIn("no fixed room any more; it was Den", self.c.tool(b"none", b"the DEN").decode())
        self.assertEqual(self.on(), "")


class Mac(Base):
    def test_told_at_the_start_and_after_a_change(self):
        self.on()
        self.assertEqual(self.var("posts"), 0)                                    # never set here (or wiped): the Mac's copy stays
        self.c.set(b"")
        self.on()
        self.assertEqual((self.var("posts"), json.loads(self.c.posted())), (1, {"room": ""}))
        self.on()
        self.c.set(b"Den")
        for _ in range(3):
            self.on()
        self.assertEqual((self.var("posts"), json.loads(self.c.posted())), (2, {"room": "Den"}))
        self.var("mac", 0)                                                        # away, then met again
        self.on()
        self.var("mac", 1)
        self.on()
        self.on()
        self.assertEqual(self.var("posts"), 3)

    def test_an_older_bridge_is_left_alone(self):
        self.var("mac", 2)
        self.c.set(b"Den")
        for _ in range(100):
            self.on()
            getattr(self.c, "pass")(5000)
        self.assertEqual((self.var("posts"), self.on()), (3, "Den"))

    def test_its_own_start_on_is_not_read(self):                                  # empty from an older one, or missing
        m = read("music.c")
        self.assertNotRegex(m, r'JS\(\w+, "start_on"\)')
        limits = m[m.index("case J_LIMITS: {"):][:700]
        self.assertNotIn("first_", limits.replace("ask_first_take", ""))


class Words(Base):
    def route(self, w):
        o = ctypes.create_string_buffer(128)
        return self.c.fr_route(w.encode(), o, 128).decode().strip("\0"), o.value.decode()

    def test_the_sentences(self):
        for w in ("Always start music in the den.", "Puffs, please always start the music in the den first.", "From now on, start music in the den.", "Start music in the den from now on.",
                  "Can you always start music in the Den?", "I'd like the music to always start in the den, please.", "Remember to always start music in the den.", "I want music to always start in the den.", "Set the first room to the den."):
            self.assertEqual(self.route(w), ("s", "den"), w)
        self.assertEqual(self.route("always start music on the bunk room"), ("s", "bunk room"))
        for w in ("No fixed room.", "No fixed room, please.", "Don\u2019t always start music.", "Forget the first room.", "No first room any more", "Can you clear the first room?", "Stop starting music first.",
                  "Please turn off the first room, thanks.", "Don't always start music first"):
            self.assertEqual(self.route(w), ("n", ""), w)
        for w in ("Don't always start music in the attic.", "Don\u2019t always start the music in the attic first, please", "Stop always starting music in the attic", "Stop starting music first in my attic any more"):
            self.assertEqual(self.route(w), ("n", "attic"), w)                      # (cleared only if it is that one: test_none_with_another_room_named)
        for w in ("Which room does it start in?", "What room does the music always start in?", "Where does music always start?", "What's the first room?", "Which room is first?", "Which room does it start in first?"):
            self.assertEqual(self.route(w)[0], "w", w)

    def test_not_these(self):
        for w in ("start music in the den", "Start the music in the den, please.", "start music in the den first", "play music in the den", "play always on my mind in the den", "always start music", "always start with a joke",
                  "Music always starts in the kitchen", "The music always starts in the den.", "Music always starts first in the den", "Remember that music always starts in the den", "Music should always start in the den",
                  "Remove the first room from the group", "Turn off the first room lights", "Clear the first room of toys", "Forget the first room we saw", "No first room is free", "No fixed room?", "There's no fixed room",
                  "Don't always start music so loud", "Don't always start music when I come in", "Music doesn't have to start in the den", "What's the first room on the tour", "Which room is first in line", "Does music always start in the den?", "Music always starts in the den?", "remember that the den is always cold", "remember the den key", "no", "no music in the den", "never mind", "which room is it playing in",
                  "what room is the meeting in", "always start my coffee in the kitchen", "pause", "", "word " * 80):
            self.assertEqual(self.route(w), ("", ""), w)

    def test_wired(self):
        t = read("live_tools.c")
        d = t[t.index("bool live_tools_delegate("):t.index("void live_tools_include(")]
        self.assertLess(d.index("if (first)"), d.index("else if (op)"))
        self.assertIn("draw ? 0 : fr_route(", d)
        self.assertIn("LT_FIRST) first_room_tool(a.a, a.b, text", t)
        tool = "".join(json.loads(x) for x in re.findall(r'"(?:[^"\\]|\\.)*"', read("first_logic.h").split("#define FR_TOOL_JSON")[1].replace("FR_TOOL", '"first_room"')))
        j = json.loads(tool)
        self.assertEqual((j["name"], j["strict"], sorted(j["parameters"]["required"])), ("first_room", True, ["action", "room"]))
        self.assertLess(len(tool), 620)
        s = read("sync.c")
        h = s[s.index("static esp_err_t h_show("):][:2600]
        self.assertLess(h.index("strstr(what, FIRST_ROOM_CMD)"), h.index("owner_guard_refuse("))
        self.assertLess(h.index("first_room_cmd("), h.index("use_log_test()"))
        m = read("main.c")
        self.assertLess(m.index("nvs_flash_init();"), m.index("    first_room_load();"))
        self.assertIn('"first_room.c" "first_logic.c"', read("CMakeLists.txt"))
        self.assertNotRegex(read("first_room.c").split("first_room_t first_room_set(")[1].split("\n}\n")[0], r"nvs_|save\(")   # flash only from LVGL's task


if __name__ == "__main__":
    unittest.main()
