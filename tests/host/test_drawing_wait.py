"""The waiting bubble: a
drawing's card is in Messages from the moment it's asked for, the newest row at the bottom while it draws. Since 29 Dec
(29 Dec) tiles fill it (an estimate from past drawings), a pencil
scribbles in its badge the whole time, and under it "Drawing <subject>" and the step it's on; the picture fills it in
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


class Look(unittest.TestCase):
    """draw_wait_logic.c: the tiles and the pencil."""
    @classmethod
    def setUpClass(cls):
        so = Path(tempfile.mkdtemp()) / "w.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Wextra", "-Werror", "-o", str(so), str(FW / "draw_wait_logic.c"), "-lm"], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.L.dw_step_text.restype = ctypes.c_char_p
        cls.L.dw_tile_rgb.restype = ctypes.c_uint32

    def test_tiles(self):
        self.assertEqual(sorted(self.L.dw_order(i) for i in range(48)), list(range(48)))   # each its own turn
        self.assertEqual([self.L.dw_tiles(p) for p in (0, 1, 500, 950, 1000)], [0, 1, 24, 46, 48])   # an estimate never fills it
        for i in range(48):
            self.assertEqual(self.L.dw_tile_rgb(i, 0), 0x33264A)   # from the bubble's own colour
            last = self.L.dw_tile_rgb(i, 0)
            for ms in range(0, 720, 20):   # eased: no jump a frame can show
                c = self.L.dw_tile_rgb(i, ms)
                self.assertLess(max(abs((c >> s & 255) - (last >> s & 255)) for s in (0, 8, 16)), 40)
                last = c
            self.assertEqual(self.L.dw_tile_rgb(i, 700), self.L.dw_tile_rgb(i, 100000))

    def test_pencil_stays_in_its_badge_and_never_jumps(self):
        a, b, n, o = (ctypes.c_int() for _ in range(4))
        last = None
        for t in range(0, 4400, 20):   # a step a frame at 50 fps, twice round
            self.L.dw_pencil(t, ctypes.byref(a), ctypes.byref(b), ctypes.byref(n), ctypes.byref(o))
            x, y = a.value / 16, b.value / 16
            self.assertLess((abs(x) + 11) ** 2 + (abs(y) + 11) ** 2, 34 ** 2)   # the 22 px glyph inside the disc
            self.assertTrue(0 <= n.value <= 40 and 0 <= o.value <= 255)
            if last: self.assertLess(max(abs(x - last[0]), abs(y - last[1])), 2.5)
            last = (x, y)
        fx, fy = ctypes.c_float(), ctypes.c_float()
        for k in range(41):
            self.L.dw_trail_pt(k, ctypes.byref(fx), ctypes.byref(fy))
            self.assertLess(fx.value ** 2 + fy.value ** 2, 32 ** 2)

    def test_steps(self):
        self.assertEqual([self.L.dw_step_text(i).decode() for i in range(3)], ["Sending your idea", "OpenAI is drawing it", "Bringing it over"])


class Wired(unittest.TestCase):
    D = (FW / "draw.c").read_text()
    N = (FW / "nav.c").read_text()
    W = (FW / "draw_wait.c").read_text()

    def test_card_from_the_start(self):
        t = body(self.D, "void draw_tick(void)")
        self.assertIn("if (d.st == DC_NONE || d.drop) continue;", t)
        self.assertIn("if (d.st == DC_LOADING) nav_chat_drawing_wait(id, 0, d.line, wait_step(d.seq));", t)
        self.assertIn("s_camcards[k].shown = true;", body(self.N, "static bool card_make("))

    def test_stays_at_the_bottom(self):
        r = body(self.N, "static lv_obj_t *chat_row(int kind)")
        self.assertIn("lv_obj_move_to_index(wr, -1);", r)
        self.assertIn("s_wait_clip = NULL;", body(self.N, "static void camcard_free_cb(lv_event_t *e)"))   # never a stale row

    def test_moves_only_where_it_can_be_seen(self):
        g = body(self.N, "void nav_chat_drawing_wait(const char *id, int permille, const char *line, int step)")
        self.assertEqual(g.count("strcmp("), 2)   # its words set only when they change
        self.assertIn("return sheet_open(SHEET_CHAT) && !s_panel && !cam_alert_showing() && !ui_frost_moving();", self.N)
        t = body(self.W, "static void tick(lv_timer_t *t)")
        self.assertIn("w->on && lv_obj_is_visible(o) && (!w->seen || w->seen())", t)
        self.assertEqual(t.count("lv_obj_invalidate(o);"), 1)   # the whole bubble only as it comes back into view
        self.assertIn("lv_obj_invalidate_area(o, &a);", t)      # else the badge and the tiles easing in

    def test_its_own_class_and_fps_line(self):
        # row pictures (ui_cache.c) vouch for plain boxes, labels and pictures only: one of those would be held still
        self.assertIn(".base_class = &lv_obj_class", self.W)
        self.assertIn("lv_obj_class_create_obj(&wait_class, parent)", self.W)
        self.assertIn('"drawing wait: %.1f fps (', self.W)
        self.assertIn("draw_wait_stop(s_camcards[k].wait);", body(self.N, "void nav_chat_drawing_state(const char *id, int state, const char *words)"))

    def test_lands_and_fails_in_place(self):
        st = body(self.N, "void nav_chat_drawing_state(const char *id, int state, const char *words)")
        self.assertIn("lv_obj_add_flag(s_camcards[k].wait, LV_OBJ_FLAG_HIDDEN); }", st)   # the tiles go on landing
        self.assertIn("else if (pic && s_camcards[k].badge) lv_obj_remove_flag(s_camcards[k].badge, LV_OBJ_FLAG_HIDDEN);", st)
        self.assertIn("camcard_fail_look(k, failed && words && *words, words);", st)   # the reason, in this same bubble
        self.assertNotIn("nav_chat_live_line(draw_fail_line(", self.D)                # and no second line

    def test_replaced_bubble_goes(self):
        self.assertIn("else if (d) d->drop = true;", body(self.D, "static void replaced(uint32_t seq)"))
        self.assertIn("if (d.drop) nav_chat_drawing_forget(id);", body(self.D, "void draw_tick(void)"))
        self.assertIn("lv_obj_delete(row);", body(self.N, "void nav_chat_drawing_forget(const char *id)"))

    def test_estimate_learns(self):
        self.assertIn("s_took[anim][s_took_n[anim]++ % DRAW_TOOK_KEEP] = s_first_at ? (int)(s_first_at - t0) : wait_ms;", self.D)

    def test_restart_leaves_no_bubble(self):
        # drawings live in RAM (s_d) and Messages' history keeps only words (chat_save): a restart mid-draw leaves nothing
        self.assertIn("static EXT_RAM_BSS_ATTR drawing_t s_d[DRAWS];", self.D)
        self.assertNotIn("chat_save", body(self.N, "static bool card_make("))
        self.assertIn("static void chat_save(const char *you, const char *claude)", self.N)

    def test_look(self):
        w = body(self.N, "static void camcard_wait_make(")
        for want in ("draw_wait_make(clip, CAMCARD_W, CAMCARD_H, s_bubble_r, camcard_wait_seen)", "inter_semibold_22", "dw_step_text(DW_SENDING)"):
            self.assertIn(want, w)
        self.assertIn("LV_SYMBOL_EDIT", self.W)   # LVGL's own pencil
        self.assertIn("#define CAMCARD_WAIT_BG DW_BG", self.N)   # dark purple while it waits (the mockup)
        self.assertIn("lv_obj_set_style_bg_color(s_camcards[k].clip, lv_color_hex(CAMCARD_WAIT_BG), 0);", self.N)


if __name__ == "__main__":
    unittest.main()
