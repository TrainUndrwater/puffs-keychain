"""ui_card (owner approved the card library, 13 Dec): layout constants, the age text, and a
press that never scales a layer or re-lays out the card."""
import ctypes, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
H = (FW / "ui_card.h").read_text()
C = (FW / "ui_card.c").read_text()
P = (FW / "ui_press.c").read_text()


class tm(ctypes.Structure):
    _fields_ = [(n, ctypes.c_int) for n in ("tm_sec", "tm_min", "tm_hour", "tm_mday", "tm_mon", "tm_year",
                                            "tm_wday", "tm_yday", "tm_isdst")] + [("tm_gmtoff", ctypes.c_long), ("tm_zone", ctypes.c_char_p)]


def T(y, mo, d, h=12, mi=0):
    return tm(0, mi, h, d, mo - 1, y - 1900, 0, 0, 0, 0, None)


class Layout(unittest.TestCase):
    def test_constants(self):
        for d in ("#define UI_CARD_H      108", "#define UI_CARD_GAP    14", "#define UI_CARD_RADIUS 26",
                  "#define UI_CARD_FILL   0x242428", "#define UI_CARD_OPA    240", "#define UI_CARD_LEAD   80",
                  "#define UI_CARD_MAIN_COL 0xFFFFFF", "#define UI_CARD_SUB_COL  0xB4B4B9"):
            self.assertIn(d, H)
        self.assertEqual(round(0.94 * 255), 240)

    def test_fonts(self):
        self.assertIn("line(col, &inter_semibold_26, UI_CARD_MAIN_COL);", C)
        self.assertIn("line(col, &inter_regular_23, UI_CARD_SUB_COL);", C)
        self.assertIn("lv_obj_set_style_text_font(l, &inter_regular_21, 0);", C)   # the top line
        self.assertIn("i ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID", C)              # age on the right


class Age(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "uc.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "ui_card_fmt.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.ui_card_age.restype = ctypes.c_char_p
        cls.lib.ui_card_age.argtypes = [ctypes.POINTER(tm), ctypes.POINTER(tm), ctypes.c_char_p, ctypes.c_size_t]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def age(self, when, now):
        buf = ctypes.create_string_buffer(24)
        return self.lib.ui_card_age(ctypes.byref(when), ctypes.byref(now), buf, 24).decode()

    def test_cases(self):
        now = T(2026, 12, 13, 22, 5)   # a Sunday
        self.assertEqual(self.age(T(2026, 12, 13, 19, 52), now), "7:52 PM")
        self.assertEqual(self.age(T(2026, 12, 13, 0, 7), now), "12:07 AM")
        self.assertEqual(self.age(T(2026, 12, 12, 23, 59), now), "Yesterday")   # by the calendar, not 24 h
        self.assertEqual(self.age(T(2026, 12, 8), now), "Tuesday")
        self.assertEqual(self.age(T(2026, 12, 7), now), "Monday")
        self.assertEqual(self.age(T(2026, 12, 6), now), "Dec 6")                 # 7 days: the date
        self.assertEqual(self.age(T(2026, 12, 2), now), "Dec 2")
        self.assertEqual(self.age(T(2026, 12, 31), T(2027, 1, 1)), "Yesterday")  # across the year
        self.assertEqual(self.age(T(2026, 12, 13, 22, 6), now), "10:06 PM")      # clock a little ahead


class Press(unittest.TestCase):
    def test_no_scaled_layer_for_objects_with_children(self):
        ex = P[P.index("static void press_exec("):]
        ex = ex[:ex.index("\n}\n")]
        scale = ex.index("lv_obj_set_style_transform_scale(o, v, 0);")
        self.assertLess(ex.index("lv_obj_check_type(o, &lv_image_class)"), scale)   # pictures only
        self.assertIn("lv_obj_set_style_transform_width(o,", ex)                    # cards: drawn size only
        self.assertNotIn("lv_obj_set_size", ex)                                       # no re-layout
        self.assertNotIn("lv_obj_update_layout", ex)

    def test_big_objects_squish_less_small_ones_unchanged(self):
        self.assertIn("#define PRESS_IN   220", P)       # buttons as #45 passed
        self.assertIn("#define PRESS_IN_BIG 246", P)
        self.assertIn("lv_obj_get_width(o) > BIG_W ? PRESS_IN_BIG : PRESS_IN", P)
        self.assertIn("#define PRESS_IN_MS  70", P)


if __name__ == "__main__":
    unittest.main()


class Additions(unittest.TestCase):
    """For Music (Sonos thread, 13 Dec): a right gutter for a tick or equalizer, and the main
    label for a marquee."""
    def test_trail(self):
        self.assertIn("void ui_card_set_trail(lv_obj_t *card, int px);", H)
        self.assertIn("void ui_card_set_trail(lv_obj_t *card, int px) { relayout(card, lead_w(card), px < 0 ? 0 : px); }", C)
        r = C[C.index("static void relayout("):]
        r = r[:r.index("\n}\n")]
        self.assertIn("lv_obj_get_style_width(card, 0) - lead - UI_CARD_PAD - trail", r)
        self.assertIn("lv_obj_set_width(col, w > 0 ? w : 0);", r)
        self.assertIn("lv_obj_set_x(col, lead);", r)
        # same as create when px is 0
        self.assertIn("lv_obj_set_size(col, w - UI_CARD_LEAD - UI_CARD_PAD, UI_CARD_H);", C)

    def test_lead(self):
        """Music Recent (13 Dec): a wider lead slot moves and narrows the text, keeping the trail;
        80 stays the default so Alerts and Speakers don't change."""
        self.assertIn("void ui_card_set_lead(lv_obj_t *card, int px);", H)
        b = C[C.index("void ui_card_set_lead("):]
        b = b[:b.index("\n}\n")]
        self.assertIn("int t = trail_w(card);", b)
        self.assertIn("relayout(card, px < 0 ? 0 : px, t < 0 ? 0 : t);", b)
        self.assertIn("lv_obj_set_size(lead, UI_CARD_LEAD, UI_CARD_H);", C)
        # the slot starts at the card's own left edge: no padding on the card or the slot
        self.assertIn("lv_obj_set_pos(lead, 0, 0);", C)
        self.assertIn("lv_obj_remove_style_all(o);", C)
        self.assertNotIn("pad_left", C[C.index("lv_obj_t *ui_card_create("):C.index("lv_obj_t *ui_card_lead(")])
        self.assertRegex(H, r"#define UI_CARD_LEAD +80 ")

    def test_main_label(self):
        self.assertIn("lv_obj_t *ui_card_main_label(lv_obj_t *card) { return part(card, T_MAIN); }", C)


class PerfLog(unittest.TestCase):
    """Perf review (13 Dec): the draw thread at the LVGL task's priority, and frame gaps in the log."""
    def test_gap_buckets(self):
        lib = Age.lib if hasattr(Age, "lib") else None
        tmp = tempfile.TemporaryDirectory()
        so = Path(tmp.name) / "g.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "ui_card_fmt.c")], check=True)
        g = ctypes.CDLL(str(so)).perf_gap_bucket
        for ms, b in ((0, 0), (20, 0), (21, 1), (33, 1), (34, 2), (50, 2), (51, 3), (250, 3)):
            self.assertEqual(g(ms), b, ms)
        tmp.cleanup()

    def test_swdraw_priority(self):
        m = (FW / "main.c").read_text()
        self.assertIn('TaskHandle_t sw = xTaskGetHandle("swdraw");', m)
        self.assertIn("vTaskPrioritySet(sw, SWDRAW_PRIO);", m)
        self.assertIn("#define SWDRAW_PRIO 6", m)
        self.assertLess(m.index('xTaskGetHandle("swdraw")'), m.index("nav_init("))
        self.assertIn("if (ms <= 250) s_gap[perf_gap_bucket(ms)]++;", m)
