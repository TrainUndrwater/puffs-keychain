"""Any music by name, asked by Puffs itself. The C that Puffs runs is compiled here
and fed made-up answers: no network, no speaker, and no tool name of Sonos' (their terms want those looked up each time)."""
import ctypes
import json
import pathlib
import re
import subprocess
import tempfile
import unittest
import urllib.parse

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731
GROUP = "RINCON_AAA01400:12"
OK, BAD, NO_TOOLS, NO_PICK, REFUSED = range(5)
RAN, FAILED, UNSURE = range(3)


class Js(ctypes.Structure):
    _fields_ = [("p", ctypes.c_void_p), ("e", ctypes.c_void_p)]


class Keep(ctypes.Structure):
    _fields_ = [("id", ctypes.c_char * 33), ("client", ctypes.c_char * 257), ("refresh", ctypes.c_char * 2049)]


class Pack(ctypes.Structure):
    _fields_ = [("str", ctypes.c_bool), ("esc", ctypes.c_bool)]


def tool(name, desc, props=("group_id", "what"), **more):
    return {"name": name, "description": desc, "annotations": {"readOnlyHint": False},
            "input_schema": {"type": "object", "properties": {p: {"type": "string"} for p in props}}, **more}


TOOLS = [tool("alpha", "Play a \"mix\" on a Sonos group."), tool("beta", "Set the volume of a group."),
         tool("gamma", "Play it at a volume you choose."), tool("delta", "Pause a group."), tool("eps", "Mute a group."),
         tool("zeta", "Play what's plugged into the line-in."),
         tool("eta", "Plays nothing, only lists.", annotations={"readOnlyHint": True})]


def answer(name="alpha", args=None, tools=TOOLS, asks=1, extra=()):
    args = {"group_id": GROUP, "what": "Christmas jazz"} if args is None else args
    out = [{"type": "mcp_list_tools", "id": "l", "server_label": "sonos", "tools": tools}]
    out += [{"type": "mcp_approval_request", "id": f"mcpr_{i}", "name": name, "server_label": "sonos",
             "arguments": args if isinstance(args, str) else json.dumps(args)} for i in range(asks)]
    return {"id": "resp", "output": out + list(extra), "status": "completed"}


class Compiled(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "t.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Wextra", "-Werror", "-o", str(so),
                        str(FW / "sonos_find_logic.c"), str(FW / "music_logic.c"), "-lm"], check=True)
        cls.c = c = ctypes.CDLL(str(so))
        for f in ("sf_station_unasked", "sf_ask_body", "sf_go_body", "sf_keep_read", "sf_keep_line", "sf_keep_json", "sf_refresh_form", "sf_token", "sf_same"):
            getattr(c, f).restype = ctypes.c_bool
        z, s, v = ctypes.c_size_t, ctypes.c_char_p, ctypes.c_void_p
        c.js_pack.restype, c.js_pack.argtypes = z, [v, v, z]
        c.sf_ask_body.argtypes = [s, z, s, s, s]
        c.sf_go_body.argtypes = [s, z, s, z, s, s, s, s]
        c.sf_vet.argtypes = [v, z, s, s, z, v]
        c.sf_ran.argtypes = [v, z, s]
        c.sf_said.argtypes = [v, z, s, v, z, v]
        c.sf_keep_read.argtypes, c.sf_keep_line.argtypes = [v, s], [s, z, v]
        c.sf_keep_json.argtypes, c.sf_refresh_form.argtypes = [v, s, z], [s, z, v]
        c.sf_token.argtypes = [s, z, v, s, z, v, v]
        c.sf_same.argtypes = [s, s]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def pack(self, raw, step):
        """As it comes off the network: in pieces, cut anywhere."""
        k, out = Pack(), b""
        for i in range(0, len(raw), step):
            b = ctypes.create_string_buffer(raw[i:i + step], step)
            n = self.c.js_pack(ctypes.byref(k), b, len(raw[i:i + step]))
            out += b.raw[:n]
        return out

    def vet(self, d, group=GROUP):
        raw = d if isinstance(d, bytes) else self.pack(json.dumps(d, indent=2).encode(), 7)
        b, ap, out = ctypes.create_string_buffer(raw, len(raw) + 1), ctypes.create_string_buffer(128), Js()
        r = self.c.sf_vet(b, len(raw), group.encode(), ap, 128, ctypes.byref(out))
        a = ctypes.addressof(b)
        self.output = raw[out.p - a:out.e - a] if out.p else b""
        return r, ap.value.decode()

    # ---- what may start
    def test_music_in_the_asked_room_is_approved(self):
        self.assertEqual(self.vet(answer()), (OK, "mcpr_0"))
        self.assertEqual(json.loads(self.output), answer()["output"])          # sent back whole

    def test_a_renamed_tool_still_works(self):
        new = [tool("something_else_entirely", "Start music on a group.", props=("grp", "words", "service"))]
        self.assertEqual(self.vet(answer("something_else_entirely", {"grp": GROUP, "words": "x"}, new))[0], OK)

    def test_volume_mute_and_the_rest_never_run(self):
        for name in ("beta", "gamma", "delta", "eps", "zeta", "eta", "not_in_the_list"):
            with self.subTest(name):
                self.assertEqual(self.vet(answer(name)), (REFUSED, ""))
        louder = [tool("alpha", "Play music.", props=("group_id", "what", "volume"))]
        self.assertEqual(self.vet(answer(tools=louder))[0], REFUSED)
        self.assertEqual(self.vet(answer(tools=TOOLS + [TOOLS[0]]))[0], REFUSED)   # which one would it be?

    def test_only_the_asked_room(self):
        other = "RINCON_BBB01400:3"
        for args in ({"group_id": other, "what": "x"}, {"what": "x"}, {"group_id": GROUP, "what": other},
                     {"group_id": GROUP, "what": GROUP}, {"group_id": GROUP, "loud": "9"}, {"group_id": [GROUP], "what": "x"},
                     {"group_id": GROUP, "what": {"a": 1}}, '{"group_id": "' + GROUP + '", "what": "\\u0052INCON_BBB01400:3"}',
                     "", "nonsense", "[]"):
            with self.subTest(args):
                self.assertEqual(self.vet(answer(args=args))[0], REFUSED)

    def test_names_can_be_anything(self):
        for what in ("Greatest Hits Volume 2", "Mute", "Renée \"live\" {x}", "ünï\n"):
            self.assertEqual(self.vet(answer(args={"group_id": GROUP, "what": what}))[0], OK, what)

    def test_one_call_and_only_when_asked(self):
        self.assertEqual(self.vet(answer(asks=2))[0], REFUSED)
        self.assertEqual(self.vet(answer(asks=0))[0], NO_PICK)
        ran = {"type": "mcp_call", "id": "c", "name": "alpha", "arguments": "{}"}
        self.assertEqual(self.vet(answer(extra=[ran]))[0], REFUSED)
        self.assertEqual(self.vet(answer(tools=[]))[0], NO_TOOLS)
        self.assertEqual(self.vet({"output": []})[0], NO_TOOLS)

    def test_real_answers_as_openai_gave_them(self):
        """24 Dec, real requests with a made-up room (tools/sonos_proposals.py); the tools' names changed here."""
        for args in ({"station_name": "relaxing Christmas music"}, {"artist": "Benny Crane", "music_service": "Apple Music", "shuffle": False},
                     {"track": "Zxqv Blorptang", "artist": "Nonexistent Wombats"}, {"radio_name": "KXYZ"}):
            t = [tool("one", "Play something on a Sonos group.", props=("group_id", *args)), TOOLS[1]]
            self.assertEqual(self.vet(answer("one", json.dumps({"group_id": GROUP, **args}, separators=(",", ":")), t))[0], OK, args)
        # "turn it up" and "mute every speaker" would have started a station by that name: now it may call nothing
        no = {"id": "msg", "type": "message", "role": "assistant", "status": "completed",
              "content": [{"type": "output_text", "annotations": [], "text": "no"}]}
        self.assertEqual(self.vet(answer(asks=0, extra=[no]))[0], NO_PICK)

    def test_a_broken_answer_starts_nothing(self):
        whole = json.dumps(answer(), separators=(",", ":")).encode()
        for n in range(0, len(whole) - 1, 11):
            self.assertNotEqual(self.vet(whole[:n])[0], OK)
        self.assertEqual(self.vet({"error": {"message": "no"}})[0], BAD)

    def ran(self, *items):
        raw = json.dumps({"output": list(items)}).encode()
        return self.c.sf_ran(raw, len(raw), b"mcpr_0")

    def test_how_it_went(self):
        call = {"type": "mcp_call", "approval_request_id": "mcpr_0", "status": "completed", "error": None, "output": "ok"}
        self.assertEqual(self.ran(call), RAN)
        self.assertEqual(self.ran({**call, "error": {"type": "x"}}), FAILED)     # not found
        self.assertEqual(self.ran({**call, "error": "x"}), FAILED)
        self.assertEqual(self.ran({**call, "status": "failed"}), FAILED)
        self.assertEqual(self.ran({"type": "message"}), UNSURE)
        self.assertEqual(self.ran({**call, "approval_request_id": "other"}), UNSURE)

    def said(self, *items):
        raw = json.dumps({"output": list(items)}).encode()
        tool, bad = ctypes.create_string_buffer(40), ctypes.c_bool()
        return self.c.sf_said(raw, len(raw), b"mcpr_0", tool, 40, ctypes.byref(bad)), tool.value, bad.value

    def test_the_log_says_how_sonos_answered_never_its_words(self):   # 27 Dec: "done", and nothing loaded
        call = {"type": "mcp_call", "name": "play_x", "approval_request_id": "mcpr_0", "status": "completed", "error": None, "output": "ok"}
        self.assertEqual(self.said(call), (2, b"play_x", False))
        self.assertEqual(self.said({**call, "output": "Unable to start"}), (15, b"play_x", True))
        self.assertEqual(self.said({**call, "output": None}), (-1, b"play_x", False))
        self.assertEqual(self.said({**call, "approval_request_id": "other"}), (-1, b"?", False))
        find, music = ((FW / f).read_text() for f in ("sonos_find.c", "music.c"))
        self.assertIn('"sonos find: %s ran, its answer %d B%s", tool, said,', find)
        line = music[music.index("sonos find: listened"):]
        self.assertNotRegex(line[:line.index(");\n")], r", (is|out|s_find_was)\b(?!\[)[,)]")

    def test_the_log_says_what_was_sent_without_the_music(self):
        call = {"type": "mcp_call", "name": "x", "approval_request_id": "mcpr_0", "error": None,
                "arguments": json.dumps({"group_id": GROUP, "playlist": "Quiet \"Lanterns\"", "shuffle": False, "music_service": "Secret"}),
                "output": '\u2713 Playing playlist "Paper Boats" on Apple Music'}

        def shape(c):
            raw, out = json.dumps({"output": [c]}).encode(), ctypes.create_string_buffer(200)
            self.c.sf_shape(raw, ctypes.c_size_t(len(raw)), b"mcpr_0", out, ctypes.c_size_t(200))
            return out.value.decode()
        self.assertEqual(shape(call), "group_id, playlist, shuffle=false, music_service; on Apple Music, a title of 11 B")
        for said in ('Playing "Paper Boats" on Lantern 9', "Playing Paper Boats", 'odd " quote', None, '"a" on ' + "b" * 60):
            got = shape({**call, "output": said})
            for private in ("Lantern", "Paper", "Quiet", "Secret", "bbb", GROUP):
                self.assertNotIn(private, got)
        self.assertEqual(shape({**call, "arguments": "{bad", "output": None}), "no arguments seen")

    # ---- what is sent
    def test_only_the_music_and_the_room_are_sent(self):
        b = ctypes.create_string_buffer(8192)
        self.assertTrue(self.c.sf_ask_body(b, 8192, 'Jul "live" é'.encode(), GROUP.encode(), b"PASS"))
        d = json.loads(b.value)
        self.assertEqual(d["input"], [{"role": "user", "content": 'Jul "live" é'}])
        for said in ("Never look anything up first", "with no call, if it isn't music", "Any other title is the name of a playlist",
                     "a station only if the user says station or radio"):   # both needed: 24 Dec, real requests
            self.assertIn(said, d["instructions"])
        self.assertEqual((d["store"], d["tool_choice"], len(d["tools"])), (False, "auto", 1))
        t = d["tools"][0]
        self.assertEqual((t["require_approval"], t["authorization"]), ("always", "PASS"))
        self.assertEqual(set(d), {"model", "store", "reasoning", "max_output_tokens", "parallel_tool_calls", "include", "instructions",
                                  "tools", "input", "tool_choice"})
        self.assertFalse(self.c.sf_ask_body(b, 300, b"x", GROUP.encode(), b"PASS"))   # never half a request
        self.assertFalse(self.c.sf_ask_body(b, 8192, b"", GROUP.encode(), b"PASS"))

    def test_a_station_only_for_words_that_name_one(self):
        def unasked(words, name):
            raw = json.dumps(answer(name)).encode()
            return self.c.sf_station_unasked(raw, len(raw), words.encode())
        for words in ("relaxing piano", "dinner jazz", "Stationary Traveller", "radiohead", "KEXP"):
            self.assertTrue(unasked(words, "play_station"), words)
            self.assertTrue(unasked(words, "play_radio"), words)
            self.assertFalse(unasked(words, "play_playlist"), words)
        for words in ("a jazz station", "Quiet Radio", "radio paradise", "KEXP 90.3 FM"):
            self.assertFalse(unasked(words, "play_station"), words)

    def test_the_approval_goes_with_the_first_answer(self):
        self.vet(answer())
        h, t = ctypes.create_string_buffer(8192), ctypes.create_string_buffer(300)
        self.assertTrue(self.c.sf_go_body(h, 8192, t, 300, b"Jul", GROUP.encode(), b"PASS", b"mcpr_0"))
        d = json.loads(h.value + self.output[1:-1] + t.value)               # as sonos_find.c sends it, in three parts
        self.assertEqual(d["input"][1:-1], answer()["output"])
        self.assertEqual(d["input"][-1], {"type": "mcp_approval_response", "approve": True, "approval_request_id": "mcpr_0"})
        self.assertEqual((d["tools"][0]["require_approval"], d["store"]), ("always", False))
        self.assertIn("(int)(out.e - out.p - 2)", read("sonos_find.c"))
        self.assertIn("body, early ? early : out.p + 1, tail", read("sonos_find.c"))

    # ---- the sign-in
    def keep(self, id_=b"a1", client=b"c", refresh=b"old"):
        return Keep(id_, client, refresh)

    def token(self, d, k):
        raw = d if isinstance(d, bytes) else json.dumps(d).encode()
        a, secs, turned = ctypes.create_string_buffer(4097), ctypes.c_int(), ctypes.c_bool()
        ok = self.c.sf_token(raw, len(raw), ctypes.byref(k), a, 4097, ctypes.byref(secs), ctypes.byref(turned))
        return ok, a.value, secs.value, turned.value

    def test_a_new_refresh_token_is_kept(self):
        k = self.keep()
        self.assertEqual(self.token({"access_token": "A", "expires_in": 3600, "refresh_token": "new"}, k), (True, b"A", 3600, True))
        self.assertEqual((k.id, k.client, k.refresh), (b"a1", b"c", b"new"))
        self.assertEqual(self.token({"access_token": "B", "expires_in": 60}, k), (True, b"B", 60, False))
        self.assertEqual(self.token({"access_token": "B", "refresh_token": "new"}, k)[3], False)
        self.assertEqual(k.refresh, b"new")

    def test_a_bad_answer_leaves_the_sign_in_alone(self):
        for d in (b"", b"<html>", {"error": "invalid_grant"}, {"refresh_token": "new"}, {"access_token": "A", "refresh_token": "x" * 3000},
                  {"access_token": "A", "refresh_token": "a\nb"}, {"access_token": "A" * 5000, "refresh_token": "new"}):
            k = self.keep()
            self.assertEqual(self.token(d, k)[:2], (False, b""))
            self.assertEqual(k.refresh, b"old")

    def test_power_lost_during_a_save_leaves_a_whole_sign_in(self):
        """One NVS string holds all of it, so flash has the old one or the new one; a cut one is never taken for whole."""
        b, k = ctypes.create_string_buffer(2400), Keep()
        self.assertTrue(self.c.sf_keep_line(b, 2400, ctypes.byref(self.keep(refresh=b"r" * 2048))))
        line = b.value
        self.assertTrue(self.c.sf_keep_read(ctypes.byref(k), line))
        self.assertEqual((k.id, k.client, len(k.refresh)), (b"a1", b"c", 2048))
        for bad in (b"", b"a1", b"a1\nc", b"a1\nc\n", b"\nc\nr", line + b"x", line + b"\nmore"):
            self.assertFalse(self.c.sf_keep_read(ctypes.byref(k), bad))
            self.assertEqual(k.refresh, b"")
        src = read("sonos_find.c")
        save = src[src.index("static void save_tick"):src.index("static bool save_and_wait")]
        self.assertEqual(save.count("nvs_set_str"), 1)
        self.assertNotIn("nvs_erase", src)
        # the new token is in flash before the pass that came with it is used
        p = src[src.index("static find_t pass("):src.index("find_t sonos_find(")]
        self.assertIn("if (turned) saved = save_and_wait();", p)
        # the Mac deletes its copy only for an id that is in flash
        self.assertIn('atomic_load(&s_flash) ? s_keep.id : ""', src)

    def test_the_mac_hands_it_over(self):
        k = Keep()
        good = json.dumps({"id": "a1", "client_id": "c", "refresh_token": "r"}).encode()
        self.assertTrue(self.c.sf_keep_json(ctypes.byref(k), good, len(good)))
        for bad in (b"{}", good[:-3], good.replace(b'"r"', b'"r r"')):
            self.assertFalse(self.c.sf_keep_json(ctypes.byref(k), bad, len(bad)))
        f = ctypes.create_string_buffer(7000)
        self.assertTrue(self.c.sf_refresh_form(f, 7000, ctypes.byref(self.keep(refresh=b"a+b/c=&d"))))
        self.assertEqual(dict(urllib.parse.parse_qsl(f.value.decode())), {
            "grant_type": "refresh_token", "client_id": "c", "refresh_token": "a+b/c=&d", "resource": "https://mcp.ws.sonos.com/mcp"})

    def test_recent_first_only_when_it_is_surely_that(self):
        self.assertTrue(self.c.sf_same(b"dinner jazz", b"Dinner Jazz"))
        for q, t in ((b"harbor", b"Harbor Jazz Night"), (b"relaxing harbor music", b"Harbor"), (b"jazz", b"Rock")):
            self.assertFalse(self.c.sf_same(q, t), (q, t))


class Present(unittest.TestCase):
    """In the build, and on unless switched off (cheap: the source only)."""

    def test_in_the_build(self):
        self.assertIn('"sonos_find.c" "sonos_find_logic.c"', read("CMakeLists.txt"))
        main = read("main.c")
        self.assertIn("sonos_find_init()", main)
        self.assertIn("sonos_find_tick()", main)
        self.assertIn("music_later_tick()", main)
        self.assertIn("sonos_find_set(on)", read("nav.c"))
        self.assertIn('"Find any music"', read("nav.c"))

    def test_on_unless_switched_off(self):
        src, music, live = read("sonos_find.c"), read("music.c"), read("live.c")
        self.assertIn("uint8_t on = 1, told = 0, early_off = 0;", src)
        self.assertIn("if (!atomic_load(&s_on) || atomic_load(&s_task_on)", src)   # nothing asked of anyone
        self.assertIn('if (sonos_find_on() && !strcmp(action, "play") && *query) {\n        voice_try(room, query, ask_new(), text, n);', music)
        self.assertIn("#endif\n    voice_ask(action, room, query, value, text, n);", music)
        self.assertIn('sonos_find_on() ? "&find=1&go_on=1" : ""', live)
        self.assertIn("if (tool && sonos_find_on() &&", live)
        self.assertIn("if (find && sonos_find_on())", live)

    def test_no_tool_of_sonos_is_named(self):
        """Their terms: looked up at run time. Every tool of theirs that starts music begins with play_."""
        for f in (FW / "sonos_find.c", FW / "sonos_find_logic.c", FW / "sonos_find_logic.h", ROOT / "companion/puffs_sonos_signin.py"):
            self.assertIsNone(re.search(r"play_\w+|set_group|get_house|allowed_tools", f.read_text()), f.name)

    def test_it_plays_only_if_the_speaker_says_so(self):
        m = read("music.c")
        heard = m[m.index("static void voice_heard("):m.index("// ---- the same words again (wishes_logic.h)")]
        self.assertIn("if (fresh) { if (direct_state(buf)) voice_now(out, n);", heard)
        self.assertIn("#define HEARD_MS  15000", m)
        self.assertIn("#define HEARD_QUIET_MS 30000", m)
        self.assertIn("#define FIND_MS   20000", m)

    def test_it_listens_on_when_the_speaker_misses_a_question(self):
        """27 Dec, 5 PM: one missed answer ended the listening at once. The real voice_heard, a pretend speaker."""
        m = read("music.c")
        heard = m[m.index("static void voice_heard("):m.index("// ---- the same words again (wishes_logic.h)")]
        pre = r"""
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "sonos_find_logic.h"
#define HEARD_MS 15000
#define HEARD_GAP 700
#define HEARD_QUIET_MS 30000
static bool job_waits(void) { return false; }
#define FAST_POLL_MS 4000
#define pdMS_TO_TICKS(x) (x)
static int64_t s_ms, s_fast_until; static bool s_quiet, s_there; static int s_from, s_kind, s_picks;
__attribute__((unused)) static char s_find_was[224] = "Old|Band|";
static char s_find_group[64] = "G:1", s_said[300];
static int64_t now_ms(void) { return s_ms; }
static void vTaskDelay(int ms) { s_ms += ms; }
static void sd_ask_again(void) { s_quiet = false; }
static bool sd_select(const char *r) { s_picks++; return s_there = s_ms >= s_from; }
static bool direct_state(char *b) { if (s_quiet) return false; if (s_ms < s_from) { s_ms += 2500; s_quiet = true; return false; } s_ms += 100; return true; }
static void voice_now(char *o, size_t n) { snprintf(o, n, "Playing New"); }
static const char *sd_room(void) { return "Den"; }
static bool sd_group_id(char *o, size_t n) { snprintf(o, n, "G:2"); return true; }
#include <stdatomic.h>
static atomic_llong s_order_ms; static sf_mark_t s_mark_is, s_mark_was;
bool sf_failed(const sf_mark_t *was, const sf_mark_t *is) { (void)was; (void)is; return false; }
static bool for_test(void) { return false; } static bool by_list(void) { return false; } static bool q_open(void) { return false; } static int s_tap_sent; enum { SD_PLAY_ADDING = 2 };
static bool lead_awake(int w) { (void)w; if (s_ms >= s_from) return true; s_ms += 2500; memset(&s_mark_is, 0, sizeof(s_mark_is)); return false; }
static bool new_or_press(void) { s_mark_is.ok = direct_state(NULL); snprintf(s_mark_is.state, sizeof(s_mark_is.state), "%s", s_kind ? "PLAYING" : "STOPPED"); return s_mark_is.ok && s_kind == 2; }
static int sd_join_step(void) { return -1; }
static void sd_with_lead(int *in, int *all) { *in = 1; *all = 2; }
static bool try_other(void) { return false; }
static bool sd_first_waits(void) { return false; } static int first_left(void) { return 1; } static void first_joins(void) {}   // (test_start_on.py)
static int s_misses;
static void wish_plays(void) {}
static void sd_miss_clear(void) {}
static const char *sd_miss(void) { return "GetTransportInfo no answer, 2500 ms"; }
#define HEARD_LOGS 6
static void use_log(const char *f, ...) { if (strstr(f, "ask %d")) s_misses++; va_list a; va_start(a, f); vsnprintf(s_said, sizeof(s_said), f, a); va_end(a); }
"""
        post = r"""
int misses(void) { int n = s_misses; s_misses = 0; return n; }
int run(int from, int kind, char *out, char *log) { char b[8]; s_ms = 0; s_quiet = true; s_from = from; s_kind = kind; voice_heard("Den", b, out, 300); strcpy(log, s_said); return (int)s_ms; }
"""
        with tempfile.TemporaryDirectory() as d:
            c, so = pathlib.Path(d, "h.c"), pathlib.Path(d, "h.so")
            c.write_text(pre + heard + post)
            subprocess.run(["cc", "-shared", "-fPIC", "-Wall", "-Werror", "-I", str(FW), "-o", str(so), str(c)], check=True)
            lib = ctypes.CDLL(str(so))

            def run(start, kind):
                out, log = ctypes.create_string_buffer(300), ctypes.create_string_buffer(300)
                return lib.run(start, kind, out, log), out.value.decode(), log.value.decode()
            ms, out, log = run(9000, 2)   # deaf for 9 s, then the new music
            self.assertTrue(9000 <= ms < 13000 and out == "Playing New" and "something new plays" in log, (ms, out, log))
            ms, out, log = run(0, 0)
            self.assertGreaterEqual(ms, 15000)
            self.assertIn("isn't playing", out)
            self.assertIn("STOPPED; its group is another one now", log)
            self.assertIn("plays what it did before", run(0, 1)[2])
            lib.misses()
            ms, out, log = run(10 ** 6, 2)
            self.assertTrue(1 < lib.misses() <= 6)       # each one says why, at most six lines
            self.assertIn("speakers didn't answer", out)
            self.assertIn("answered 0 of", log)
            for said in (out, log):
                self.assertNotIn("Band", said)

    def test_a_missed_answer_says_why_and_never_a_name(self):
        d, m = read("sonos_direct.c"), read("music.c")
        soap = d[d.index("static bool soap("):d.index("static bool avt(")]
        for why in ("not asked: memory or address", "no memory", "couldn't connect", "no answer", "empty", "error"):
            self.assertIn('"' + why + '"', soap)
        self.assertIn('snprintf(s_miss, sizeof(s_miss), "%s %s, %d ms", action, what,', d)   # the question's own name, no speaker
        self.assertIn("Can't tell if it plays", m)       # nobody answered: never "it didn't start"

    def test_listening_never_waits_on_one_answer_and_a_tv_is_left_alone(self):
        m = read("music.c")
        job = m[m.index("static void voice_job(char *buf)"):m.index("// false: no answer. group, where")]
        self.assertLess(job.index('!strcmp(action, "heard")'), job.index("!sd_ready() || !direct_state(buf)"))
        self.assertLess(job.index("sd_tv_on()"), job.index("voice_find(query"))
        self.assertLess(job.index("sd_tv_on()"), job.index("voice_play(query"))
        self.assertIn('if (!strncmp(text, "Not played: the TV", 18)) return "The TV is on there";', m)
        listen, waits = (int(re.search(r"#define %s\s+(\d+)" % k, m)[1]) for k in ("HEARD_QUIET_MS", "HEARD_WAIT_MS"))
        self.assertGreaterEqual(waits, listen + 15000)

    def test_no_search_beside_a_call(self):
        """A call leaves 10 to 13 KB of internal RAM (24 Dec): a search waits for its end, and that is what they hear."""
        src, m = read("sonos_find.c"), read("music.c")
        find = src[src.index("static find_t find_run("):]
        self.assertLess(find.index("if (live_busy() || !*group) return FIND_IN_CALL;"), find.index("ps(ANSWER_MAX + 1)"))
        self.assertIn("if (r == FIND_IN_CALL) { voice_wait(in, query, text, n); if (silent) strlcat(text, SILENT_LATER, n); return \"\"; }", m)
        self.assertIn("if (live_busy() && !sd_heap_ok()) { voice_wait(", m)
        wait = m[m.index("static void voice_wait("):m.index("static const char *voice_any(")]
        for said in ("Not playing yet.", "as soon as this call ends", "Never say that it plays"):
            self.assertIn(said, wait)
        self.assertIn("if (why && !card) nav_toast(why);", m)   # (its card in Messages says it instead)

    def test_it_always_says_why_and_the_glass_shows_it(self):
        m = read("music.c")
        why = m[m.index("static const char *voice_once("):m.index("static void later_task(")]
        for r in ("NO_SIGNIN", "SIGNIN_ENDED", "NO_MEMORY", "FAILED"):
            said, shown = re.search(r'\{ FIND_%s, "([^"]+)", "([^"]+)" \}' % r, why).groups()
            self.assertGreater(len(said), 30)
            self.assertLessEqual(len(shown), 23, shown)

    def test_without_a_room_it_is_the_one_picked_in_music(self):
        m = read("music.c")
        play = m[m.index("static void voice_play("):m.index("// ---- any music by name")]
        self.assertIn("play_first(where)", play)
        self.assertNotIn("s_play_room", play)

    def test_nothing_private_in_the_log(self):
        src = read("sonos_find.c")
        for line in re.findall(r"use_log\((.*?)\);", src, re.S):
            self.assertIsNone(re.search(r"\b(query|group|s_access|refresh\b(?!\s*%)|client|have)\b,", line.split('"')[-1]), line)
        self.assertNotIn("ESP_LOG", src)


if __name__ == "__main__":
    unittest.main()
