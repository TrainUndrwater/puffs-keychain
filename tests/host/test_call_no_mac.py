"""A call never ends because the Mac went away (22 Dec: "Lost your Mac, so I ended the call" after
63 s at -71 to -74 dBm, and a "Mac not connected" notice while chatting; the goal is no Mac dependencies).
The sound already goes straight to OpenAI, so Puffs carries the call on by itself with its own tools; a tool that
needs the Mac is answered in words; the Mac's offline state is debounced and never shown during a call."""
import ctypes
import json
import pathlib
import re
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731

LT_NONE, LT_WEATHER, LT_MUSIC, LT_DRAW, LT_MAC_ONLY = range(5)
EV_DELEGATED = 6


class Route(ctypes.Structure):
    _fields_ = [("kind", ctypes.c_int), ("a", ctypes.c_char * 12), ("b", ctypes.c_char * 128), ("c", ctypes.c_char * 80),
                ("v", ctypes.c_int)]


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


class Compiled(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "t.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Wextra", "-Werror", "-I", str(FW), "-o", str(so),
                        *(str(FW / f) for f in ("live_tools_logic.c", "vnotes_logic.c", "live_kit_logic.c", "live_logic.c", "draw_logic.c")), "-lm"],
                       check=True)
        cls.c = ctypes.CDLL(str(so))
        for f in ("lt_commentary", "lt_output", "live_carry_on", "mac_gone", "draw_intent"):
            getattr(cls.c, f).restype = ctypes.c_bool
        cls.c.lt_route.argtypes = [ctypes.c_char_p, ctypes.c_bool, ctypes.POINTER(Route)]
        cls.c.lt_commentary.argtypes = cls.c.lt_output.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_char_p]
        cls.c.live_carry_on.argtypes = [ctypes.c_bool] * 3
        cls.c.mac_gone.argtypes = [ctypes.c_int, ctypes.c_int64, ctypes.c_bool]
        cls.c.draw_intent.argtypes = [ctypes.c_char_p]
        cls.c.live_solo_event.argtypes = [ctypes.c_char_p]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def route(self, words):
        r = Route()
        w = words.encode()
        k = self.c.lt_route(w, self.c.draw_intent(w), ctypes.byref(r))
        self.assertEqual(k, r.kind)
        return k, r.a.decode(), r.b.decode(), r.c.decode(), r.v

    # ---- the Mac lost mid-call: the call continues (only once OpenAI's answer is in and nothing else ends it)
    def test_carry_on_only_with_a_session(self):
        self.assertTrue(self.c.live_carry_on(True, False, False))
        self.assertFalse(self.c.live_carry_on(False, False, False))   # no answer yet: no call to carry
        self.assertFalse(self.c.live_carry_on(True, True, False))     # you hung up meanwhile
        self.assertFalse(self.c.live_carry_on(True, False, True))     # OpenAI's side dropped too

    def test_lookups_for_the_mac_are_seen(self):
        self.assertEqual(self.c.live_solo_event(b"session.delegation.created"), EV_DELEGATED)

    # ---- and the lookups go to Puffs' own tools
    def test_routes_to_puffs_tools(self):
        self.assertEqual(self.route("What's the weather like?")[:3], (LT_WEATHER, "", ""))
        self.assertEqual(self.route("Is it going to rain in Paris, Texas tomorrow?")[:3], (LT_WEATHER, "", "Paris, Texas"))
        self.assertEqual(self.route("will it rain in the morning")[:3], (LT_WEATHER, "", ""))   # home, not "the morning"
        self.assertEqual(self.route("Pause the music")[:2], (LT_MUSIC, "pause"))
        self.assertEqual(self.route("skip this song")[:2], (LT_MUSIC, "next"))
        self.assertEqual(self.route("turn it up a bit")[:2], (LT_MUSIC, "louder"))
        self.assertEqual(self.route("set the volume to 30"), (LT_MUSIC, "volume", "", "", 30))
        self.assertEqual(self.route("What's playing?")[:2], (LT_MUSIC, "now"))
        self.assertEqual(self.route("Play jazz in the kitchen"), (LT_MUSIC, "play", "kitchen", "jazz", 0))
        for said, rooms in (("play jazz everywhere but the den, the attic", "everywhere but the den, the attic"),   # never a part of them
                            ("play jazz upstairs, please", "upstairs"), ("Play jazz upstairs and in the den.", "upstairs and in the den"),
                            ("play jazz in the den and the attic now", "den and the attic"), ("play jazz in all the rooms", "in all the rooms")):
            self.assertEqual(self.route(said), (LT_MUSIC, "play", rooms, "jazz", 0), said)
        self.assertEqual(self.route("play up there and everywhere")[2:4], ("", "up there and everywhere"))   # a title's own word
        self.assertEqual(self.route("play some music")[:4], (LT_MUSIC, "play", "", ""))
        self.assertEqual(self.route("Draw me a picture of the weather")[0], LT_DRAW)   # a drawing, never the forecast

    def test_mac_only_and_unknown(self):
        for w in ("Check my email", "What's on my calendar tomorrow?", "What did the cameras see?", "Add milk to the shopping list",
                  "What's Grandma's phone number?"):
            self.assertEqual(self.route(w)[0], LT_MAC_ONLY, w)
        self.assertEqual(self.route("Who won the game last night?")[0], LT_NONE)
        self.assertEqual(self.route("")[0], LT_NONE)

    # ---- a Mac-only tool gives a spoken "unavailable", never an ended call
    def test_mac_only_is_said_in_words(self):
        h = read("live_tools_logic.h")
        no_mac = re.search(r'#define LT_NO_MAC_TEXT \\\n((?:\s*".*"\s*\\?\n)+)', h).group(1)
        text = "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', no_mac))
        self.assertIn("The Mac isn't reachable right now", text)
        out = ctypes.create_string_buffer(2300)
        self.assertTrue(self.c.lt_commentary(out, 2300, b"item_9", text.encode()))
        ev = json.loads(out.value)
        self.assertEqual(ev, {"type": "session.commentary.append", "delegation_id": "item_9", "content": text})
        self.assertTrue(self.c.lt_output(out, 2300, b"call_7", text.encode()))   # a function call of the Mac's
        self.assertEqual(json.loads(out.value)["item"]["output"], text)
        self.assertFalse(self.c.lt_commentary(out, 2300, b'x"}', b"hi"))    # an id we won't echo
        self.assertTrue(self.c.lt_commentary(out, 2300, b"d1", b'say "hi"\n'))
        self.assertEqual(json.loads(out.value)["content"], 'say "hi" ')

    # ---- the "Mac offline" state: debounced under 15 s, and never during a call
    def test_offline_debounced(self):
        self.assertFalse(self.c.mac_gone(3, 14999, False))   # three misses inside 15 s: a gap, not gone
        self.assertFalse(self.c.mac_gone(2, 60000, False))
        self.assertTrue(self.c.mac_gone(3, 15000, False))
        self.assertFalse(self.c.mac_gone(9, 600000, True))   # in a call: never
        self.assertIn("#define MAC_GONE_MS 15000", read("live_kit_logic.h"))


class Hooks(unittest.TestCase):
    def setUp(self):
        self.lv = read("live.c")

    def test_mac_lost_mid_call_carries_on(self):
        run = body(self.lv, "static bool run_link(char *sdp, int64_t began)")
        carry = run.index("if (k <= 0 && live_carry_on(s_ms_answer > 0, atomic_load(&s_stop), talking ? link_gone() : atomic_load(&s_down))) { carry = true; break; }")
        self.assertLess(carry, run.index('why("Lost your Mac, so I ended the call.")'))   # only before OpenAI answered
        self.assertIn("carry_from_mac(began, talking ? s_t0 + s_ms_up : 0);", run)
        self.assertLess(run.index("carry_from_mac("), run.index("\ndone:\n"))   # and the close after it, as every end
        # every other end in a call through the Mac closes the session itself: the Mac no longer ends it on a dropped line
        self.assertIn('live_rtc_send("{\\"type\\":\\"session.close\\"}");   // ended here', run)

    def test_tools_route_to_puffs(self):
        cm = body(self.lv, "static bool carry_from_mac(int64_t began, int64_t talk_at)")
        self.assertIn("atomic_store(&s_carry, true);", cm)
        self.assertNotIn("s_solo", cm)                 # no "Mac is off" line in Messages
        self.assertNotIn("why(", cm)                   # and no reason: the call goes on
        ask = body(self.lv, "static char *carry_tools(cJSON *s)")   # sent in carry_on, tried till it goes (test_tool_list_fits.py)
        self.assertIn("s_tools_ev = carry_tools(s);", cm)
        self.assertIn("puffs_tools(cJSON_GetObjectItem(dl, \"responses\"), DRAW_TOOL_HINT \" \" LT_CARRY_HINT)", ask)
        self.assertIn('cJSON_AddStringToObject(up, "type", "session.update");', ask)
        self.assertIn("carry_on(s_sid, kit ? key : NULL, began, talk_at, most_ms, true, \"hung up\");", cm)
        self.assertIn("memset(key, 0, KIT_KEY_MAX + 1);", cm)
        self.assertIn("static bool on_puffs(void) { return atomic_load(&s_solo) || atomic_load(&s_carry); }", self.lv)
        tool = body(self.lv, "static void on_tool(cJSON *j)")
        self.assertIn("if (on_puffs() && type && what", tool)
        self.assertIn('(atomic_load(&s_carry) && name && strcmp(name, "draw") && live_tools_refuse(call_id))', tool)
        ev = body(self.lv, "static void on_event(const char *json, size_t n)")
        self.assertIn("if (e == EV_DELEGATED && atomic_load(&s_carry)) {", ev)
        loop = body(self.lv, "static bool carry_on(")
        self.assertIn("deleg_tick();", loop)
        self.assertIn("live_tools_delegate(id, said, draw_intent(said));", body(self.lv, "static void deleg_tick(void)"))
        self.assertIn("if (looking || owed || deleg_waiting()) heard = now_ms();", loop)   # the quiet minute waits for them
        self.assertIn("owed = owed || more;", loop)     # commentary needs no response.create
        self.assertIn('if (live_sid_ok(sid)) strlcpy(s_sid, sid, sizeof(s_sid));', body(self.lv, "static void on_frame("))

    def test_mac_only_never_ends_the_call(self):
        lt = read("live_tools.c")
        self.assertIn("else strlcpy(text, a.lookup ? LT_NO_LOOKUP_TEXT : LT_NO_MAC_TEXT, sizeof(text));   // never ends the call", lt)
        self.assertIn("a.deleg ? lt_commentary(out, most, a.id, text) : lt_output(out, most, a.id, text)", lt)
        self.assertNotIn("live_stop", lt)

    def test_log_lines(self):
        for line in ("live: Mac lost mid-call, carrying on by itself (tools on Puffs)", "live: Mac back"):
            self.assertIn(f'use_log_keep("{line}");', self.lv)
            self.assertLess(len(line), 112)
        loop = body(self.lv, "static bool carry_on(")
        self.assertIn("if (carry && !back && mac_status_checks() != checks) {", loop)   # once, and the tools stay on Puffs
        self.assertLess(len("live carried on: 600 s, closed with the hang-up, time limit"), 112)

    def test_no_notice_during_a_call(self):
        ms = read("mac_status.c")
        self.assertIn("if (!s_gone && mac_gone(failures, now - failing_since, live_busy())) {", ms)
        self.assertIn("if (s_online && mac_gone(wifi_gone, now - wifi_since, live_busy())) {", ms)   # a Wi-Fi blip too
        self.assertEqual(ms.count("s_online = false;"), 2)   # only those two ways
        lc = read("live_chat.c")
        self.assertNotIn("live_solo()", lc)   # no line for calls begun without the Mac either (29 Dec)
        self.assertIn("bool live_solo(void) { return atomic_load(&s_solo); }", self.lv)


class Bridge(unittest.TestCase):
    def test_the_mac_lets_go_instead_of_ending(self):
        ln = (ROOT / "companion" / "puffs_live_link.py").read_text()
        self.assertIn("session.let_go()", ln)
        self.assertIn('going = send(b"L", json.dumps({"sid": session.sid}).encode())', ln)
        lv = (ROOT / "companion" / "puffs_live.py").read_text()
        self.assertIn("if not did or did in self.asked or self.carried:", lv)


if __name__ == "__main__":
    unittest.main()
