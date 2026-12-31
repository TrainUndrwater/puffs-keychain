"""A second draw ask while one draws
: the same picture is left alone, a change to it is drawn again merged ("Adding ..."), a
different picture waits its turn (one at most); in doubt the one drawing is kept. The voice is told which."""
import ctypes, json, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
SAME, CHANGE, NEW = 0, 1, 2
STARTED, CHANGED, QUEUED, SAME_R, FULL, NOT = range(6)


class Kind(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = Path(tempfile.mkdtemp())
        so = d / "x.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "draw_logic.c")], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.L.draw_kind.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_size_t]
        cls.L.draw_reply_text.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_int, ctypes.c_char_p]
        cls.L.draw_tool_output_text.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_char_p]
        cls.L.draw_tool_output_text.restype = ctypes.c_bool

    def kind(self, cur, nxt):
        b = ctypes.create_string_buffer(48)
        return self.L.draw_kind(cur.encode(), nxt.encode(), b, 48), b.value.decode()

    def test_change_merged(self):
        k, added = self.kind("a fluffy corgi doing the twist, disco style",
                             "a fluffy corgi doing the twist, disco style, with a mirror ball")
        self.assertEqual(k, CHANGE)
        self.assertEqual(added, "mirror ball")
        self.assertEqual(self.kind("a red fox in the snow", "a red fox in the snow at night, purple sky")[0], CHANGE)

    def test_a_long_description_keeps_its_newest_change(self):   # 29 Dec: 160 bytes cut it off the end
        base = ("a fluffy corgi doing the twist, disco style, wearing a red hat and tiny sunglasses, on a sandy beach at sunset "
                "with palm trees, a purple surfboard and three seagulls watching from a wooden fence")
        self.L.draw_subject_clean.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p]
        cut = ctypes.create_string_buffer(321)
        self.L.draw_subject_clean(cut, 321, (base + ", holding a balloon").encode())
        self.assertTrue(cut.value.endswith(b"holding a balloon"))
        self.assertEqual(self.kind(base, cut.value.decode()), (CHANGE, "holding balloon"))

    def test_same_left_alone(self):
        self.assertEqual(self.kind("a fluffy corgi dancing", "fluffy corgi dancing")[0], SAME)
        self.assertEqual(self.kind("a fluffy corgi dancing", "Draw a fluffy Corgi dancing, please")[0], SAME)
        self.assertEqual(self.kind("two dogs dancing", "two dog dancing")[0], SAME)   # a plural isn't new

    def test_different_waits(self):
        self.assertEqual(self.kind("a fluffy corgi dancing", "a castle on a hill at sunset"), (NEW, ""))
        # one word shared of four isn't a change of the old picture: in doubt, the old one is kept
        self.assertEqual(self.kind("a goofy heron in sunglasses", "a goofy penguin surfing a wave")[0], NEW)

    def test_replies_are_plain_json_safe(self):
        b = ctypes.create_string_buffer(360)
        for r in (STARTED, CHANGED, QUEUED, SAME_R, FULL, NOT):
            self.L.draw_reply_text(b, 360, r, b'a "quoted" \\ corgi')
            v = b.value.decode()
            self.assertNotIn('"', v)
            self.assertNotIn("\\", v)
            o = ctypes.create_string_buffer(640)
            self.assertTrue(self.L.draw_tool_output_text(o, 640, b"call_1", v.encode()), (r, v))
            j = json.loads(o.value.decode())
            self.assertEqual(j["item"]["output"], v)
        self.L.draw_reply_text(b, 360, STARTED, b"a corgi")
        self.assertIn("call draw again with the whole picture and the change", b.value.decode())
        self.assertIn("Anything else, just answer", b.value.decode())
        self.assertFalse(self.L.draw_tool_output_text(ctypes.create_string_buffer(640), 640, b"call_1", b'bad "x"'))


class Wired(unittest.TestCase):
    D = (FW / "draw.c").read_text()

    def test_start_decides(self):
        self.assertIn("kind = cs[0] ? draw_kind(cs, s, added, sizeof(added)) : DK_NEW;", self.D)
        self.assertIn("if (kind == DK_SAME) { draw_reply_text(s_reply, sizeof(s_reply), DR_SAME, s); return true; }", self.D)
        self.assertIn("bool can = cur == atomic_load(&s_now) || cur == atomic_load(&s_job_draw);", self.D)
        self.assertIn('if (added[0]) draw_ring_line(d->line, sizeof(d->line), "Adding", added);', self.D)

    def test_queue_one_at_most(self):
        self.assertIn("bool full = s_q.on && !newer;", self.D)
        # 29 Dec: a change to the one waiting takes its place, so a third change in a row isn't turned away
        self.assertIn("bool newer = qs[0] && draw_kind(qs, s, qa, sizeof(qa)) != DK_NEW;", self.D)
        self.assertIn("draw_reply_text(s_reply, sizeof(s_reply), full ? DR_FULL : DR_QUEUED, s);", self.D)
        self.assertIn("if (go) start_as(qs, qanim, false, qa[0] ? qa : NULL);", self.D)   # once the last has landed

    def test_voice_told(self):
        self.assertIn("draw_tool_output_text(s_tool_out, sizeof(s_tool_out), cJSON_GetStringValue(cJSON_GetObjectItem(item, \"call_id\")), draw_reply())",
                      (FW / "live.c").read_text())
        self.assertIn("char s_tool_out[640];", (FW / "live.c").read_text())
        self.assertIn("{ draw_start(a.c); strlcpy(text, draw_reply(), sizeof(text)); }", (FW / "live_tools.c").read_text())

    def test_small(self):
        self.assertIn("static EXT_RAM_BSS_ATTR char s_reply[360];", self.D)   # in PSRAM: nothing new in internal RAM
        self.assertIn("static EXT_RAM_BSS_ATTR struct { bool on; bool anim;", self.D)


if __name__ == "__main__":
    unittest.main()
