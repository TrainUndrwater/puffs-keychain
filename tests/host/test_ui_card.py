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
        # 24 (owner, 13 Dec: 26 read large) with 2 px before the sub line
        self.assertIn("lv_obj_t *m = line(col, &inter_semibold_24, UI_CARD_MAIN_COL);", C)
        self.assertIn("lv_obj_set_style_margin_bottom(m, UI_CARD_MAIN_GAP, 0);", C)
        self.assertRegex(H, r"#define UI_CARD_MAIN_GAP 2 ")
        self.assertNotIn("inter_semibold_26", C)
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
        t = C[C.index("void ui_card_set_trail("):]
        t = t[:t.index("\n}\n")]
        self.assertIn("lv_obj_get_style_width(card, 0) - lead - UI_CARD_PAD - px", t)
        self.assertIn("if (px < 0) px = 0;", t)
        self.assertIn("lv_obj_set_width(col, w > 0 ? w : 0);", t)
        # same as create when px is 0
        self.assertIn("lv_obj_set_size(col, w - UI_CARD_LEAD - UI_CARD_PAD, UI_CARD_H);", C)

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

    def test_no_draw_thread(self):
        """perf/30fps (13 Dec) ran LVGL without a draw thread (LV_OS_NONE); the build that had it froze
        three times on battery, so the draw thread is back (LV_OS_FREERTOS, test_freeze_diag) with
        its priority fix, and the LVGL task keeps its 12 KB."""
        m = (FW / "main.c").read_text()
        cfg = (FW.parent / "sdkconfig.defaults").read_text()
        self.assertIn("CONFIG_LV_OS_FREERTOS=y", cfg)
        self.assertIn("SWDRAW_PRIO", m)
        self.assertIn("#define LVGL_STACK (12 * 1024)", m)
        self.assertIn(".lv_adapter_cfg.task_stack_size = LVGL_STACK,", m)
        self.assertIn("if (ms <= 250) s_gap[perf_gap_bucket(ms)]++;", m)


class SetLead(unittest.TestCase):
    """ui_card_set_lead (13 Dec, Music Recent's 122 px slot): the real set_lead and set_trail,
    compiled against a three-object stand-in for LVGL (card, lead, text column)."""
    STUB = r"""
#include <stdint.h>
typedef struct lv_obj_t { int w, x; struct lv_obj_t *kids[2]; } lv_obj_t;
#define UI_CARD_LEAD 80
#define UI_CARD_PAD 14
enum { K_LEAD, K_COL };
static lv_obj_t *lv_obj_get_child(lv_obj_t *o, int i) { return o->kids[i]; }
static int lv_obj_get_style_width(lv_obj_t *o, int part) { (void)part; return o->w; }
static void lv_obj_set_width(lv_obj_t *o, int w) { o->w = w; }
static void lv_obj_set_x(lv_obj_t *o, int x) { o->x = x; }
static lv_obj_t card, lead, col;
void make(int w) {   /* as ui_card_create lays them out */
    card.w = w; card.kids[0] = &lead; card.kids[1] = &col;
    lead.w = UI_CARD_LEAD; lead.x = 0; col.w = w - UI_CARD_LEAD - UI_CARD_PAD; col.x = UI_CARD_LEAD;
}
lv_obj_t *the_card(void) { return &card; }
int lead_w(void) { return lead.w; }
int col_x(void) { return col.x; }
int col_w(void) { return col.w; }
"""

    @classmethod
    def setUpClass(cls):
        def fn(sig):
            b = C[C.index(sig):]
            return b[:b.index("\n}\n") + 3]
        src = cls.STUB + fn("void ui_card_set_trail(") + fn("void ui_card_set_lead(")
        cls.tmp = tempfile.TemporaryDirectory()
        c, so = Path(cls.tmp.name) / "lead.c", Path(cls.tmp.name) / "lead.so"
        c.write_text(src)
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(c)], check=True)
        L = cls.L = ctypes.CDLL(str(so))
        L.the_card.restype = ctypes.c_void_p
        L.ui_card_set_lead.argtypes = L.ui_card_set_trail.argtypes = [ctypes.c_void_p, ctypes.c_int]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_default_is_80(self):
        self.assertIn("#define UI_CARD_LEAD   80", H)
        self.L.make(420)
        self.assertEqual((self.L.lead_w(), self.L.col_x(), self.L.col_w()), (80, 80, 420 - 80 - 14))

    def test_122_moves_and_narrows_the_text(self):
        self.L.make(420)
        self.L.ui_card_set_lead(self.L.the_card(), 122)
        self.assertEqual((self.L.lead_w(), self.L.col_x(), self.L.col_w()), (122, 122, 420 - 122 - 14))

    def test_trail_kept_either_order(self):
        L = self.L
        L.make(420); L.ui_card_set_trail(L.the_card(), 56); L.ui_card_set_lead(L.the_card(), 122)
        self.assertEqual((L.col_x(), L.col_w()), (122, 420 - 122 - 14 - 56))
        L.make(420); L.ui_card_set_lead(L.the_card(), 122); L.ui_card_set_trail(L.the_card(), 56)
        self.assertEqual((L.col_x(), L.col_w()), (122, 420 - 122 - 14 - 56))
        L.ui_card_set_trail(L.the_card(), 0)                     # given back
        self.assertEqual(L.col_w(), 420 - 122 - 14)
        L.ui_card_set_lead(L.the_card(), 80)                     # and back to the default
        self.assertEqual((L.lead_w(), L.col_x(), L.col_w()), (80, 80, 420 - 80 - 14))


class AlertIconInline(unittest.TestCase):
    """Owner, 13 Dec: the alert's icon on the first line (icon, source, age), no lead slot."""
    def test_top_icon(self):
        self.assertIn("lv_obj_t *ui_card_top_icon(lv_obj_t *card, int w);", H)
        b = C[C.index("lv_obj_t *ui_card_top_icon("):]
        b = b[:b.index("\n}\n")]
        self.assertIn("lv_obj_t *top = part(card, T_TOP);", b)
        self.assertIn("lv_obj_align(ic, LV_ALIGN_LEFT_MID, 0, 0);", b)
        self.assertIn("lv_obj_align(lv_obj_get_child(top, 0), LV_ALIGN_LEFT_MID, w + UI_CARD_ICON_GAP, 0);", b)

    def test_alerts_use_it_and_music_does_not(self):
        w = (FW / "watch.c").read_text()
        m = (FW / "music.c").read_text()
        card = w[w.index("static void alert_card_in("):]
        card = card[:card.index("\n}\n")]
        # Watch-style alerts (18 Dec 7:37 PM) draw their own content-tall card in the library's fill
        self.assertNotIn("ui_card_create", card)
        self.assertIn("#define AW_FILL      UI_CARD_FILL", w)
        self.assertIn("#define AW_FILL_OPA  LV_OPA_COVER", w)   # opaque in Alerts: a plain fill per scroll frame (20 Dec)
        self.assertNotIn("ui_card_top_icon", m)


class LvglStack(unittest.TestCase):
    """13 Dec: an alert opening into chat left the 8 KB LVGL task 252 bytes. 12 KB, in internal RAM
    (nav.c writes NVS from the LVGL task; a flash write from a PSRAM stack asserts), and the perf
    line reports what is left."""
    def test_stack_size_and_log(self):
        m = (FW / "main.c").read_text()
        self.assertIn("#define LVGL_STACK (12 * 1024)", m)
        self.assertIn(".lv_adapter_cfg.task_stack_size = LVGL_STACK,", m)
        self.assertNotIn("stack_in_psram = true", m)
        self.assertIn('xTaskGetHandle("lvgl")', m)
        self.assertIn("LVGL stack left %u B of %u", m)


class PressHalo(unittest.TestCase):
    """Owner, 13 Dec: touching a Music control should show a light circle that grows and shrinks
    with the squish. One shared halo object in ui_press, behind the button, no children (no layer)."""
    def test_library(self):
        h = (FW / "ui_press.h").read_text()
        c = (FW / "ui_press.c").read_text()
        self.assertIn("void ui_press_add_halo(lv_obj_t *o);", h)
        self.assertIn("#define HALO_OPA   51", c)
        self.assertIn("#define HALO_NUM   5", c)
        self.assertIn("#define HALO_FROM  180", c)
        self.assertIn("lv_obj_move_to_index(s_halo, lv_obj_get_index(o));", c)
        self.assertIn("halo_anim(256, PRESS_IN_MS, lv_anim_path_ease_out);", c)
        self.assertIn("halo_anim(0, PRESS_OUT_MS, lv_anim_path_ease_out);", c)
        self.assertNotIn("transform_scale(s_halo", c)
        # a cancelled press (page swipe, lv_indev_reset) takes the halo away too
        cancel = c[c.index("void ui_press_cancel(void)"):c.index("void ui_press_squeeze")]
        self.assertIn("halo_hide(o);", cancel)

    def test_music_round_buttons(self):
        m = (FW / "music.c").read_text()
        rb = m[m.index("static lv_obj_t *round_btn("):m.index("// the transport: on Now playing and on Controls")]
        self.assertIn("ui_press_add_halo(b);", rb)
        self.assertNotIn("pressable(b,", rb)
