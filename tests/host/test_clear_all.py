"""Clear all alerts on Puffs (29 Dec): its two pills, the Undo, the one send."""
import ctypes
import pathlib
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
W = (FW / "watch.c").read_text()


class S(ctypes.Structure):
    _fields_ = [("on", ctypes.c_bool), ("send", ctypes.c_bool), ("until", ctypes.c_int64), ("at", ctypes.c_int64),
                ("pending", ctypes.c_int64), ("try_at", ctypes.c_int64), ("refused", ctypes.c_int)]


def fn(name):
    i = W.index(name)
    return W[i:W.index("\n}\n", i)]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.d.name) / "l.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-I", str(FW), "-o", str(so), str(FW / "alerts_clear_logic.c")], check=True)
        L = cls.L = ctypes.CDLL(str(so))
        b, i, q, p = ctypes.c_bool, ctypes.c_int, ctypes.c_int64, ctypes.POINTER(S)
        for n, a, r in (("all_pill", [i, b], b), ("other", [i, b, b], i), ("tap", [p, q, q, b], None), ("shown", [p, q], None),
                        ("due", [p, q, b, b, b], b), ("end", [p, b], b), ("holds_list", [p], b), ("send_now", [p, q], b),
                        ("answer", [p, q, i, q], b)):
            f = getattr(L, "aclear_" + n)
            f.argtypes, f.restype = a, r

    @classmethod
    def tearDownClass(cls):
        cls.d.cleanup()

    def tapped(self, at=5000, send=True):
        s = S()
        self.L.aclear_tap(s, 1000, at, send)
        self.L.aclear_shown(s, 1300)
        return s

    def test_no_pills_at_0_and_1(self):
        for n in (0, 1):
            self.assertFalse(self.L.aclear_all_pill(n, False))
            self.assertEqual(self.L.aclear_other(n, False, False), 0)

    def test_n_is_what_still_waits_and_never_both_pills(self):
        self.assertEqual(self.L.aclear_other(14, False, False), 14)   # past the 12 Puffs has
        self.assertEqual(self.L.aclear_other(14, False, True), 0)
        self.assertEqual(self.L.aclear_other(14, True, False), 0)
        self.assertTrue(self.L.aclear_all_pill(2, False))
        self.assertFalse(self.L.aclear_all_pill(2, True))

    def test_undo_sends_nothing(self):
        s = self.tapped()
        self.assertTrue(self.L.aclear_holds_list(s))
        self.assertTrue(self.L.aclear_end(s, True))
        self.assertEqual(s.pending, 0)
        self.assertFalse(self.L.aclear_holds_list(s))
        self.assertFalse(self.L.aclear_end(s, False))   # the close after it: nothing either
        self.assertEqual(s.pending, 0)

    def test_the_end_sends_once_and_nothing_before(self):
        for now, open_, talk, awake in ((7300, True, False, True), (2000, False, False, True), (2000, True, True, True), (2000, True, False, False)):
            s = self.tapped()
            self.assertFalse(self.L.aclear_due(s, 7299, True, False, True))
            self.assertFalse(self.L.aclear_send_now(s, 7299))
            self.assertTrue(self.L.aclear_due(s, now, open_, talk, awake))
            self.L.aclear_end(s, False)
            self.assertEqual(s.pending, 5000)
            self.assertFalse(self.L.aclear_due(s, now, open_, talk, awake))
            self.assertTrue(self.L.aclear_send_now(s, now))
            self.assertTrue(self.L.aclear_answer(s, 5000, 200, now))
            self.L.aclear_end(s, False)
            self.assertFalse(self.L.aclear_send_now(s, now + 10**6))

    def test_a_failed_send_waits_and_goes_again(self):
        s = self.tapped()
        self.L.aclear_end(s, False)
        for _ in range(50):   # the Mac off all day
            self.assertFalse(self.L.aclear_answer(s, 5000, 0, 8000))
        self.assertTrue(self.L.aclear_holds_list(s))
        self.assertFalse(self.L.aclear_send_now(s, 8001))
        self.assertTrue(self.L.aclear_send_now(s, 38000))
        self.L.aclear_tap(s, 40000, 9000, True)   # another before it went: one request for both
        self.L.aclear_end(s, False)
        self.assertEqual(s.pending, 9000)
        self.assertFalse(self.L.aclear_answer(s, 5000, 200, 41000))
        self.assertTrue(self.L.aclear_answer(s, 9000, 200, 41000))

    def test_a_bridge_that_says_no_doesnt_hide_alerts_for_good(self):
        s = self.tapped()
        self.L.aclear_end(s, False)
        self.assertEqual([self.L.aclear_answer(s, 5000, 400, 8000) for _ in range(5)], [False] * 4 + [True])
        self.assertFalse(self.L.aclear_holds_list(s))

    def test_made_up_ones_are_never_sent(self):
        s = self.tapped(send=False)
        self.assertFalse(self.L.aclear_end(s, False))
        self.assertEqual(s.pending, 0)


class Presence(unittest.TestCase):
    def test_both_pills(self):
        self.assertIn('ac_pill(list, 44, &inter_semibold_20, "Clear all", ac_go)', fn("static void ac_all_row("))
        self.assertIn("else { alert_cards(s_list); ac_all_row(s_list); }", W)
        self.assertIn('"Clear other %d", s_ac_other_n = n)', fn("static void ac_other_show(void)   // after"))
        self.assertIn("lv_color_hex(0x111114)", fn("static void ac_other_show(void)   // after"))   # stands out over a card
        self.assertIn("ac_other_show();", fn("static void slot_gone("))
        self.assertIn("#define AC_PILL_FILL 0x242428", W)
        self.assertIn("lv_obj_set_ext_click_area(b, 8);", fn("static lv_obj_t *ac_pill("))   # 44 px, 60 to the touch
        self.assertIn('"Undo", ac_undo', fn("static void ac_undo_rows("))

    def test_a_swipe_on_a_pill_is_no_tap(self):
        c = fn("static void ac_pill_cb(")
        self.assertIn("s_ap.no = list_moving();", c)
        self.assertLess(c.index("if (code != LV_EVENT_CLICKED || s_ap.no) return;"), c.index("ui_haptic_tap();"))
        self.assertIn("static bool app_can(", W)
        self.assertIn("ac_other_hide();", fn("static void close_lift_begin("))

    def test_every_close_ends_it(self):
        for f in ("static void close_all(void)\n", "static void sw_done_close("):
            self.assertIn('ac_end("closed", false);', fn(f))
        d = fn("static void sw_done_close(")
        self.assertLess(d.index("ac_end("), d.index("close_all();"))
        self.assertIn("talk_busy() || live_busy(), app_screen_awake()", fn("void watch_tick(void)"))

    def test_the_macs_list_waits(self):
        p = fn("static void parse_summary(")
        self.assertLess(p.index("if (aclear_holds_list(&s_ac))"), p.index("s_d.n = 0;"))
        self.assertIn("(s_poll_now || now_ms() > next_poll) && !ac_holds_list()", W)

    def test_a_pass_or_a_made_up_touch_never_sends(self):
        self.assertIn("ac_take(made_up || screen_pass_running())", W)
        self.assertIn("macs && !made_up", fn("static bool ac_take("))
        self.assertIn("(void *)(intptr_t)ui_fps_made_up()", W)

    def test_unsent_is_kept_over_a_restart(self):
        self.assertIn('nvs_set_i64(h, "alerts_clr", want)', fn("static void ac_save("))
        self.assertIn('nvs_get_i64(h, "alerts_clr", &s_ac_nvs)', fn("void watch_init("))
        self.assertNotIn("nvs_", fn("static void ac_send("))   # the worker's stack is in PSRAM


if __name__ == "__main__":
    unittest.main()
