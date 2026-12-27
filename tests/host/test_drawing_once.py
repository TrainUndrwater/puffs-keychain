"""One reveal per drawing, and its picture lands last
Since the waiting
card exists from the start, its PICTURE state went by before the full-screen decode set s_full, so the
placeholder (which cancels the card's own reveal) never ran and the card revealed it again once its picture came."""
import ctypes, pathlib, subprocess, tempfile, unittest

HERE = pathlib.Path(__file__).resolve().parent
FW = HERE.parents[1] / "firmware" / "main"
read = lambda n: (FW / n).read_text()


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


class RevealTake(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = tempfile.mkdtemp()
        so = pathlib.Path(d) / "dl.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-I", str(FW), "-o", str(so), str(FW / "draw_logic.c")], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.L.draw_reveal_take.restype = ctypes.c_bool

    def test_once_per_drawing(self):
        t = self.L.draw_reveal_take
        self.assertTrue(t(0, 7))       # the first
        self.assertFalse(t(7, 7))      # dismissed, then a late ask (its picture binding): no reopen
        self.assertTrue(t(7, 8))       # the next drawing: its own reveal
        self.assertFalse(t(0, 0))


class Source(unittest.TestCase):
    def test_play_mark_on_picture(self):
        t = body(read("draw.c"), "void draw_tick(void)")
        st = t.index("nav_chat_drawing_state(id, d.st,")
        self.assertIn("if (d.st == DC_PICTURE && d.anim && d.gid) nav_chat_drawing_anim(id);", t[st:])

    def test_draw_guard(self):
        d = read("draw.c")
        cr = body(d, "void draw_card_reveal(const char *id)")
        self.assertIn("if (!draw_reveal_take(atomic_load(&s_revealed), seq)) return;", cr)
        fs = body(d, "static int full_show(uint32_t seq, bool reveal)")
        self.assertLess(fs.index("atomic_store(&s_revealed, seq);"), fs.index("cam_alert_reveal("))
        # a tap opens through DE_TAP / s_job_open without s_reveal: never guarded
        self.assertNotIn("s_revealed", body(d, "static void open_one(uint32_t seq)"))

    def test_placeholder_every_tick(self):
        t = body(read("draw.c"), "void draw_tick(void)")
        i = t.index("uint32_t fu = atomic_load(&s_full);")
        # outside the dirty loop: after it, before the bind
        self.assertGreater(i, t.index("if (!d.seq || !d.dirty) continue;"))
        self.assertLess(i, t.index("uint32_t b = atomic_load(&s_bind);"))
        self.assertEqual(t.count("nav_chat_drawing_placeholder("), 1)

    def test_first_picture_lands_last(self):
        tk = body(read("nav.c"), "static void camcard_take(int k, media_pic_t *m)")
        self.assertLess(tk.index("bool first_px = !s_camcards[k].had_px;"), tk.index("s_camcards[k].had_px = true;"))
        self.assertIn("if (first_px && s_camcards[k].shown) { camcard_to_bottom(k); if (!chat_finger_scroll()) scroll_newest(); }", tk)


if __name__ == "__main__":
    unittest.main()


class StageLogNotFlooded(unittest.TestCase):   # Dozens of the same line a second
    def test_rate_limited(self):
        sm = body(read("sprites.c"), "static uint8_t *stage_make(void)\n{")
        self.assertIn("if (m || !s_fails || now - s_said_us > 30000000LL) {", sm)
        self.assertLess(sm.index("if (m || !s_fails"), sm.index('"STILL no room"'))
        self.assertIn("read stage made after %d tries", sm)
