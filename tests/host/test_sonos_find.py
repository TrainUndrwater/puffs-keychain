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
        for f in ("sf_ask_body", "sf_go_body", "sf_keep_read", "sf_keep_line", "sf_keep_json", "sf_refresh_form", "sf_token", "sf_same"):
            getattr(c, f).restype = ctypes.c_bool
        z, s, v = ctypes.c_size_t, ctypes.c_char_p, ctypes.c_void_p
        c.js_pack.restype, c.js_pack.argtypes = z, [v, v, z]
        c.sf_ask_body.argtypes = [s, z, s, s, s]
        c.sf_go_body.argtypes = [s, z, s, z, s, s, s, s]
        c.sf_vet.argtypes = [v, z, s, s, z, v]
        c.sf_ran.argtypes = [v, z, s]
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
        for what in ("Greatest Hits Volume 2", "Mute", "Beyoncé \"live\" {x}", "ünï\n"):
            self.assertEqual(self.vet(answer(args={"group_id": GROUP, "what": what}))[0], OK, what)

    def test_one_call_and_only_when_asked(self):
        self.assertEqual(self.vet(answer(asks=2))[0], REFUSED)
        self.assertEqual(self.vet(answer(asks=0))[0], NO_PICK)
        ran = {"type": "mcp_call", "id": "c", "name": "alpha", "arguments": "{}"}
        self.assertEqual(self.vet(answer(extra=[ran]))[0], REFUSED)
        self.assertEqual(self.vet(answer(tools=[]))[0], NO_TOOLS)
        self.assertEqual(self.vet({"output": []})[0], NO_TOOLS)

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

    # ---- what is sent
    def test_only_the_music_and_the_room_are_sent(self):
        b = ctypes.create_string_buffer(8192)
        self.assertTrue(self.c.sf_ask_body(b, 8192, 'Jul "live" é'.encode(), GROUP.encode(), b"PASS"))
        d = json.loads(b.value)
        self.assertEqual(d["input"], [{"role": "user", "content": 'Jul "live" é'}])
        self.assertEqual((d["store"], d["tool_choice"], len(d["tools"])), (False, "required", 1))
        t = d["tools"][0]
        self.assertEqual((t["require_approval"], t["authorization"]), ("always", "PASS"))
        self.assertEqual(set(d), {"model", "store", "reasoning", "max_output_tokens", "parallel_tool_calls", "include", "instructions",
                                  "tools", "input", "tool_choice"})
        self.assertFalse(self.c.sf_ask_body(b, 300, b"x", GROUP.encode(), b"PASS"))   # never half a request
        self.assertFalse(self.c.sf_ask_body(b, 8192, b"", GROUP.encode(), b"PASS"))

    def test_the_approval_goes_with_the_first_answer(self):
        self.vet(answer())
        h, t = ctypes.create_string_buffer(8192), ctypes.create_string_buffer(300)
        self.assertTrue(self.c.sf_go_body(h, 8192, t, 300, b"Jul", GROUP.encode(), b"PASS", b"mcpr_0"))
        d = json.loads(h.value + self.output[1:-1] + t.value)               # as sonos_find.c sends it, in three parts
        self.assertEqual(d["input"][1:-1], answer()["output"])
        self.assertEqual(d["input"][-1], {"type": "mcp_approval_response", "approve": True, "approval_request_id": "mcpr_0"})
        self.assertEqual((d["tools"][0]["require_approval"], d["store"]), ("always", False))
        self.assertIn("(int)(out.e - out.p - 2)", read("sonos_find.c"))
        self.assertIn("body, out.p + 1, tail", read("sonos_find.c"))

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
    """In the build, and off unless switched on (cheap: the source only)."""

    def test_in_the_build(self):
        self.assertIn('"sonos_find.c" "sonos_find_logic.c"', read("CMakeLists.txt"))
        main = read("main.c")
        self.assertIn("sonos_find_init()", main)
        self.assertIn("sonos_find_tick()", main)
        self.assertIn("sonos_find_set(on)", read("nav.c"))
        self.assertIn('"Find any music"', read("nav.c"))

    def test_off_unless_switched_on(self):
        src, music, live = read("sonos_find.c"), read("music.c"), read("live.c")
        self.assertIn("uint8_t on = 0, told = 0;", src)
        self.assertIn("if (!atomic_load(&s_on) || !want", src)             # nothing asked of the Mac
        self.assertIn('if (sonos_find_on() && !strcmp(action, "play") && *query) { voice_any(room, query, text, n); return; }\n'
                      "#endif\n    voice_ask(action, room, query, value, text, n);", music)
        self.assertIn('sonos_find_on() ? "&find=1" : ""', live)
        self.assertIn("if (tool && sonos_find_on() &&", live)
        self.assertIn("if (find && sonos_find_on())", live)

    def test_no_tool_of_sonos_is_named(self):
        """Their terms: looked up at run time. Every tool of theirs that starts music begins with play_."""
        for f in (FW / "sonos_find.c", FW / "sonos_find_logic.c", FW / "sonos_find_logic.h", ROOT / "companion/puffs_sonos_signin.py"):
            self.assertIsNone(re.search(r"play_\w+|set_group|get_house|allowed_tools", f.read_text()), f.name)

    def test_it_plays_only_if_the_speaker_says_so(self):
        m = read("music.c")
        heard = m[m.index("static void voice_heard("):m.index("static void voice_job(char *buf)")]
        self.assertIn("if (fresh) { voice_now(out, n); return; }", heard)
        self.assertIn("#define HEARD_MS  8000", m)
        self.assertIn("#define FIND_MS   20000", m)

    def test_nothing_private_in_the_log(self):
        src = read("sonos_find.c")
        for line in re.findall(r"use_log\((.*?)\);", src, re.S):
            self.assertIsNone(re.search(r"\b(query|group|s_access|refresh\b(?!\s*%)|client|have)\b,", line.split('"')[-1]), line)
        self.assertNotIn("ESP_LOG", src)


if __name__ == "__main__":
    unittest.main()
