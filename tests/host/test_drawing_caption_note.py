"""The whole prompt should show, and the voice must not say a finished drawing didn't finish. The waiting card showed one line of the prompt (cut at 26 characters, the rest wrapped out of its box); the
call's voice was never told a drawing had landed, so asked, it guessed. Now the card shows the whole prompt up to four
lines ("…" at a word past ~120 characters), and as a picture lands in a call GPT gets a system note (no reply asked)."""
import ctypes, json, pathlib, subprocess, tempfile, unittest

HERE = pathlib.Path(__file__).resolve().parent
FW = HERE.parents[1] / "firmware" / "main"
read = lambda n: (FW / n).read_text()


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = tempfile.mkdtemp()
        so = pathlib.Path(d) / "dl.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-I", str(FW), "-o", str(so), str(FW / "draw_logic.c")], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.L.draw_landed_note.restype = ctypes.c_bool

    def line(self, subject):
        b = ctypes.create_string_buffer(144)
        self.L.draw_ring_line(b, 144, b"Drawing", subject.encode())
        return b.value.decode()

    def test_short_whole(self):
        self.assertEqual(self.line("a red fox"), "Drawing red fox")

    def test_two_and_four_lines_whole(self):
        two = "a colorful cartoon of a friendly robot chef kicking a ball"
        self.assertEqual(self.line(two), "Drawing " + two[2:])   # was cut at "colorful cartoon of"
        four = ("a colorful cartoon of a friendly robot chef in a red helmet kicking a ball past a goalie on a "
                "sunny field with fans")
        self.assertEqual(self.line(four), "Drawing " + four[2:])

    def test_very_long_ends_at_a_word(self):
        s = "a " + " ".join(["wonderful"] * 30)
        out = self.line(s)
        self.assertTrue(out.endswith("…"))
        self.assertTrue(out[:-1].endswith("wonderful"))
        self.assertLessEqual(len(out.encode()), 143)

    def test_lines_capped(self):
        f = self.L.draw_wait_lines
        self.assertEqual(f(27, 27, 4), 1)
        self.assertEqual(f(54, 27, 4), 2)
        self.assertEqual(f(108, 27, 4), 4)
        self.assertEqual(f(400, 27, 4), 4)
        self.assertEqual(f(0, 27, 4), 1)

    def test_landed_note_is_json_no_reply(self):
        b = ctypes.create_string_buffer(512)
        self.assertTrue(self.L.draw_landed_note(b, 512, 'a fox "quoted"\\n'.encode(), True, False))
        j = json.loads(b.value.decode())
        self.assertEqual(j["type"], "session.thinking.append")   # GPT-Live: no conversation.item.create
        self.assertIsNone(j["delegation_id"])
        self.assertIn("finished", j["content"])
        self.assertNotIn("response.create", b.value.decode())
        self.assertTrue(self.L.draw_landed_note(b, 512, b"a fox", False, False))
        self.assertIn("could not be made", json.loads(b.value.decode())["content"])


class Source(unittest.TestCase):
    def test_card_fits_its_lines(self):
        n = read("nav.c")
        fit = body(n, "static void camcard_wait_fit(lv_obj_t *wait, lv_obj_t *rline, const char *line)")
        self.assertIn("draw_wait_lines(sz.y, lh, CAMCARD_WAIT_LINES)", fit)
        self.assertIn("draw_wait_place(wait, 98 - DW_BADGE / 2 - up, 194 + (lines - 1) * lh - up);", fit)   # badge, words and bar centred together
        self.assertIn("#define CAMCARD_WAIT_LINES 4", n)
        self.assertIn("camcard_wait_fit(wait, rline, line);", body(n, "static void camcard_wait_make("))
        self.assertIn("camcard_wait_fit(s_camcards[k].wait, s_camcards[k].rline, line);", n)
        # four lines, the pencil and its bar fit the bubble's height (274): 64 to 206 with one line, half of three more each way
        self.assertTrue(64 - 3 * 27 // 2 > 10 and 206 + 3 * 27 - 3 * 27 // 2 < 264)

    def test_landing_tells_the_call(self):
        lf = body(read("draw.c"), "static void landed(uint32_t seq, const char *how)")
        self.assertLess(lf.index("if (!atomic_compare_exchange_strong(&s_pending, &e, 0)) return;"), lf.index("live_draw_landed(subj, true, fell);"))
        d = read("draw.c")
        self.assertLess(d.index("live_draw_landed(said, false, false);"), d.index("if (s_first_r == -2) { reveal_now(seq); shown(seq, s_first_r); }"))   # the final failure only
        self.assertGreater(d.index("live_draw_landed(said, false, false);"), d.index("draw_cut_retry("))
        lv = read("live.c")
        self.assertIn("if (atomic_load(&s_note_due) && !atomic_load(&s_tool_due) && live_rtc_send(s_note_out))", lv)
        self.assertIn("static inline void live_draw_landed(const char *subject, bool ok, bool from_words)", read("live.h"))
