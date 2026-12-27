"""The waiting bubble: a
drawing's card is in Messages from the moment it's asked for, the newest row at the bottom while it draws, with a ring
(an estimate from past drawings) round the brush badge and "Drawing <subject>" under it; the picture fills it in
place, a failure says why in place, a replaced ask's bubble goes, and nothing waits across a restart."""
import ctypes, re, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


def body(src, sig):
    i = src.index(sig)
    j = src.index("\n{", i)
    depth, k = 0, j + 1
    while True:
        if src[k] == "{": depth += 1
        elif src[k] == "}":
            depth -= 1
            if depth == 0: return src[i:k + 1]
        k += 1


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = Path(tempfile.mkdtemp())
        so = d / "x.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "draw_logic.c")], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.L.draw_est_ms.argtypes = [ctypes.POINTER(ctypes.c_int), ctypes.c_int, ctypes.c_bool]
        cls.L.draw_ring_line.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_char_p]

    def est(self, xs, anim):
        a = (ctypes.c_int * max(1, len(xs)))(*xs)
        return self.L.draw_est_ms(a, len(xs), anim)

    def test_estimate(self):
        self.assertEqual(self.est([], True), 75000)          # none timed yet: the defaults
        self.assertEqual(self.est([], False), 25000)
        self.assertEqual(self.est([61000, 84000, 60000], True), 61000)   # the median
        self.assertEqual(self.est([60000, 80000], True), 70000)
        self.assertEqual(self.est([0, 0, 50000], True), 50000)            # empty slots skipped

    def test_ring_never_full(self):
        R = self.L.draw_ring_permille
        self.assertEqual(R(0, 60000), 0)
        self.assertEqual(R(60000, 60000), 900)                 # 90% at the estimate
        self.assertGreater(R(30000, 60000), 450)               # eases out: ahead early, slowing near 90%
        prev = 0
        for t in range(0, 600000, 5000):                        # ten minutes: always rising, never past 95%
            r = R(t, 60000)
            self.assertGreaterEqual(r, prev)
            self.assertLessEqual(r, 950)
            prev = r
        self.assertLess(R(600000, 60000), 951)

    def test_line(self):
        b = ctypes.create_string_buffer(64)
        self.L.draw_ring_line(b, 64, b"Drawing", b"a fluffy corgi")
        self.assertEqual(b.value.decode(), "Drawing fluffy corgi")
        self.L.draw_ring_line(b, 64, b"Adding", b"a disco ball")
        self.assertEqual(b.value.decode(), "Adding disco ball")
        self.L.draw_ring_line(b, 64, b"Drawing", b"Fluffy Corgi doing the Twist under a mirror ball")
        v = b.value.decode()   # the whole prompt now
        self.assertEqual(v, "Drawing Fluffy Corgi doing the Twist under a mirror ball")


class Wired(unittest.TestCase):
    D = (FW / "draw.c").read_text()
    N = (FW / "nav.c").read_text()

    def test_card_from_the_start(self):
        t = body(self.D, "void draw_tick(void)")
        self.assertIn("if (d.st == DC_NONE || d.drop) continue;", t)
        self.assertIn("if (d.st == DC_LOADING) nav_chat_drawing_ring(id, 0, d.line);", t)
        self.assertIn("s_camcards[k].shown = true;", body(self.N, "static bool card_make("))

    def test_stays_at_the_bottom(self):
        r = body(self.N, "static lv_obj_t *chat_row(int kind)")
        self.assertIn("lv_obj_move_to_index(wr, -1);", r)
        self.assertIn("s_wait_clip = NULL;", body(self.N, "static void camcard_free_cb(lv_event_t *e)"))   # never a stale row

    def test_ring_once_a_second_on_glass_only(self):
        t = body(self.D, "void draw_tick(void)")
        self.assertIn("bool ring_due = now_ms() - ring_at >= 1000;", t)
        g = body(self.N, "void nav_chat_drawing_ring(const char *id, int permille, const char *line)")
        self.assertIn("bool seen = sheet_open(SHEET_CHAT) && !s_panel;", g)
        self.assertIn("lv_arc_get_value(s_camcards[k].ring) != permille", g)   # only a change redraws

    def test_lands_and_fails_in_place(self):
        st = body(self.N, "void nav_chat_drawing_state(const char *id, int state, const char *words)")
        self.assertIn("else lv_obj_add_flag(s_camcards[k].rbox, LV_OBJ_FLAG_HIDDEN);", st)   # the ring goes on landing
        self.assertIn("else if (pic && s_camcards[k].badge) lv_obj_remove_flag(s_camcards[k].badge, LV_OBJ_FLAG_HIDDEN);", st)
        self.assertIn("camcard_fail_look(k, failed && words && *words, words);", st)   # the reason, in this same bubble
        self.assertNotIn("nav_chat_live_line(draw_fail_line(", self.D)                # and no second line

    def test_replaced_bubble_goes(self):
        self.assertIn("else if (d) d->drop = true;", body(self.D, "static void replaced(uint32_t seq)"))
        self.assertIn("if (d.drop) nav_chat_drawing_forget(id);", body(self.D, "void draw_tick(void)"))
        self.assertIn("lv_obj_delete(row);", body(self.N, "void nav_chat_drawing_forget(const char *id)"))

    def test_estimate_learns(self):
        self.assertIn("s_took[anim][s_took_n[anim]++ % DRAW_TOOK_KEEP] = wait_ms;", self.D)

    def test_restart_leaves_no_bubble(self):
        # drawings live in RAM (s_d) and Messages' history keeps only words (chat_save): a restart mid-draw leaves nothing
        self.assertIn("static EXT_RAM_BSS_ATTR drawing_t s_d[DRAWS];", self.D)
        self.assertNotIn("chat_save", body(self.N, "static bool card_make("))
        self.assertIn("static void chat_save(const char *you, const char *claude)", self.N)

    def test_ring_look(self):
        w = body(self.N, "static void camcard_wait_make(")
        for want in ("lv_arc_set_rotation(ring, 270);", "lv_obj_set_style_arc_width(ring, 5, LV_PART_INDICATOR);",
                     "lv_obj_set_style_arc_opa(ring, 64, LV_PART_MAIN);", "CAMCARD_C_DRAW", "LV_SYMBOL_EDIT", "inter_semibold_22"):
            self.assertIn(want, w)
        self.assertIn("#define CAMCARD_WAIT_RING   74", self.N)
        self.assertIn("#define CAMCARD_WAIT_BADGE 52", self.N)
        self.assertIn("#define CAMCARD_WAIT_BG 0x33264A", self.N)   # dark purple while it waits (the mockup)
        self.assertIn("lv_obj_set_style_bg_color(s_camcards[k].clip, lv_color_hex(CAMCARD_WAIT_BG), 0);", self.N)


if __name__ == "__main__":
    unittest.main()
