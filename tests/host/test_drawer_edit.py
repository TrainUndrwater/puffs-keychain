"""The drawer's order, like iOS (owner, 22 Dec 6:50 PM: "can we build a hold-wiggling-move app within the app drawer?
similar to ios?"; 6:51 PM: "when it takes, trigger a music down haptic"). The maths (drawer_edit_logic.c, run here)
and the wiring in nav.c / main.c."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
NAV = (FW / "nav.c").read_text()
MAIN = (FW / "main.c").read_text()


def fn(src, head):   # the definition (its "{" on the next line), not a forward declaration
    i = -1
    while True:
        i = src.index(head, i + 1)
        if src[src.index("\n", i) + 1:].startswith("{"):
            return src[i:src.index("\n}\n", i)]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "de.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "drawer_edit_logic.c")], check=True)
        cls.L = ctypes.CDLL(str(so))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def order(self, saved, known):
        k = (ctypes.c_int8 * len(known))(*known)
        out = (ctypes.c_int8 * 12)()
        n = self.L.de_order_parse(saved, k, len(known), out)
        return list(out[:n])

    def fmt(self, order):
        o = (ctypes.c_int8 * len(order))(*order)
        buf = ctypes.create_string_buffer(64)
        self.L.de_order_format(o, len(order), buf, 64)
        return buf.value

    def test_order_persists_and_new_apps_go_last(self):
        known = [0, 1, 7, 8, 2, 9, 10]
        self.assertEqual(self.order(b"", known), known)                       # nothing kept: the default
        self.assertEqual(self.order(b"10,0,1,7,8,2,9", known), [10, 0, 1, 7, 8, 2, 9])
        self.assertEqual(self.order(self.fmt([10, 0, 1, 7, 8, 2, 9]), known), [10, 0, 1, 7, 8, 2, 9])   # round trip
        self.assertEqual(self.order(b"10,0,1", known), [10, 0, 1, 7, 8, 2, 9])  # apps it didn't know: at the end
        self.assertEqual(self.order(b"10,10,99,x,0", known), [10, 0, 1, 7, 8, 2, 9])   # repeats and strangers dropped
        self.assertEqual(self.order(b"5,0", [0, 1]), [0, 1])                   # an app gone: dropped

    def test_drag_reorders(self):
        def move(o, a, b):
            arr = (ctypes.c_int8 * len(o))(*o)
            self.L.de_order_move(arr, len(o), a, b)
            return list(arr)
        self.assertEqual(move([0, 1, 2, 3, 4], 0, 3), [1, 2, 3, 0, 4])
        self.assertEqual(move([0, 1, 2, 3, 4], 4, 1), [0, 4, 1, 2, 3])
        self.assertEqual(move([0, 1, 2], 1, 1), [0, 1, 2])
        self.assertEqual(move([0, 1, 2], 0, 9), [0, 1, 2])                    # out of range: nothing

    def test_slot_under_the_finger(self):
        s = lambda x, y, n=7: self.L.de_slot_at(x, y, n, 109, 124, 146, 166)
        self.assertEqual([s(109, 146), s(233, 146), s(357, 146)], [0, 1, 2])
        self.assertEqual([s(109, 312), s(357, 312), s(109, 478)], [3, 5, 6])
        self.assertEqual(s(357, 478), 6)                                      # past the last app: the last slot
        self.assertEqual(s(-50, -90), 0)
        self.assertEqual(s(170, 146), 0)                                      # nearer the first column

    def test_last_row_centred(self):   # owner, 23 Dec 7:36 AM: "a single icon on a single row ... centered"
        x = lambda slot, n: self.L.de_slot_x(slot, n, 109, 124)
        self.assertEqual([x(i, 7) for i in range(7)], [109, 233, 357, 109, 233, 357, 233])   # 7: one in the middle
        self.assertEqual([x(6, 8), x(7, 8)], [171, 295])                                     # 8: two, centred between
        self.assertEqual([x(i, 9) for i in range(6, 9)], [109, 233, 357])                    # a full row doesn't move
        self.assertEqual([x(i, 6) for i in range(6)], [109, 233, 357, 109, 233, 357])

    def test_drop_targets_follow_the_centring(self):
        s = lambda xx, y, n: self.L.de_slot_at(xx, y, n, 109, 124, 146, 166)
        self.assertEqual([s(109, 478, 7), s(233, 478, 7), s(357, 478, 7)], [6, 6, 6])
        self.assertEqual([s(171, 478, 8), s(295, 478, 8), s(109, 478, 8), s(357, 478, 8)], [6, 7, 6, 7])
        self.assertEqual(s(357, 312, 8), 5)                                                 # full rows as before
        self.assertIn("de_slot_x(slot, s_order_n,", NAV)                                    # nav.c places tiles by it

    def test_apples_curve(self):   # coordinator's research, 8:49 PM: sine, ±3° here, 130 ms each way, no bob (10:27 PM: up and down)
        L = self.L
        L.de_angle.restype = ctypes.c_float
        L.de_angle.argtypes = [ctypes.c_uint32, ctypes.c_uint32]
        a = [L.de_angle(t, 0) for t in range(0, 260, 5)]
        self.assertAlmostEqual(max(a), 3.0, places=2)
        self.assertAlmostEqual(min(a), -3.0, places=2)
        self.assertAlmostEqual(L.de_angle(65, 0), 3.0, places=3)             # the peak a quarter in: 130 ms each way
        self.assertAlmostEqual(L.de_angle(260, 0), L.de_angle(0, 0), places=4)
        steps = [abs(a[i + 1] - a[i]) for i in range(len(a) - 1)]
        self.assertLess(max(steps), 0.75)                                    # smooth: no jump of a tilt at 5 ms
        self.assertEqual({L.de_sway(t, 0) for t in range(0, 260, 5)}, {-2, -1, 0, 1, 2})   # side to side, with the swing
        self.assertNotEqual(L.de_angle(10, 0), L.de_angle(10, 100))          # its own phase

    def test_levels_all_on_one_canvas(self):   # Characters pulsed (8:49 PM): every tilt the same size, scale 1
        L = self.L
        L.de_level_deg.restype = ctypes.c_float
        L.de_level_deg.argtypes = [ctypes.c_int, ctypes.c_int]
        L.de_level.argtypes = [ctypes.c_float, ctypes.c_int]
        self.assertEqual([round(L.de_level_deg(k, 9), 2) for k in range(9)], [-3, -2.25, -1.5, -0.75, 0, 0.75, 1.5, 2.25, 3])
        self.assertEqual(L.de_level(0.0, 9), 4)
        self.assertEqual(L.de_level(2.9, 9), 8)
        self.assertEqual(L.de_level(-1.4, 5), 1)
        L.de_levels_for.argtypes = [ctypes.c_size_t, ctypes.c_int, ctypes.c_size_t]
        f = 136 * 152 * 3
        self.assertEqual(L.de_levels_for(7 * 9 * f, 7, f), 9)
        self.assertEqual(L.de_levels_for(7 * 9 * f - 1, 7, f), 7)
        self.assertEqual(L.de_levels_for(7 * 3 * f - 1, 7, f), 1)
        made = sorted(L.de_make_order(i, 9) for i in range(8))
        self.assertEqual(made, [0, 1, 2, 3, 5, 6, 7, 8])                      # every tilt but the upright one, which is the picture
        self.assertEqual(L.de_make_order(8, 9), -1)
        nav = NAV
        mk = fn(nav, "static void de_make_some(int budget)")
        self.assertIn("de_rotate565a8(s_de.px[id][mid], DE_UNIT_W, DE_UNIT_H, px, DE_UNIT_W, DE_UNIT_H, de_level_deg(k, s_de.levels), 1.0f);", mk)
        self.assertIn("de_frame(&s_de.dsc[id][k], px, DE_UNIT_W, DE_UNIT_H);", mk)
        self.assertEqual(nav.count("de_frame(&s_de.dsc["), 2)                 # the upright one and the tilts: one size
        self.assertIn("de_frame(&s_de.dsc[id][mid], px, DE_UNIT_W, DE_UNIT_H);", mk)

    def test_held_icon_wiggles_till_it_moves(self):   # Characters "expanding and contracting" (8:49 PM): it lifted on the hold
        cb = fn(NAV, "static void tile_edit_cb(lv_event_t *e)")
        lp = cb[cb.index("if (c == LV_EVENT_LONG_PRESSED) {"):cb.index("if (!s_de.on) return;")]
        self.assertNotIn("de_lift(", lp)
        self.assertIn("if (LV_ABS(p.x - s_de.down.x) + LV_ABS(p.y - s_de.down.y) < DE_DRAG_PX) return;", cb)

    def test_frames_made_by_turning(self):
        w = 100
        px = bytearray(w * w * 3)
        for y in range(w):
            for x in range(w):
                inside = 10 <= x < 90 and 10 <= y < 90
                px[(y * w + x) * 2:(y * w + x) * 2 + 2] = (0xF800 if x < 50 else 0x001F).to_bytes(2, "little")
                px[w * w * 2 + y * w + x] = 255 if inside else 0
        src = (ctypes.c_uint8 * len(px)).from_buffer(px)
        D = 104
        dst = (ctypes.c_uint8 * (D * D * 3))()
        self.L.de_rotate565a8.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_void_p, ctypes.c_int, ctypes.c_int,
                                          ctypes.c_float, ctypes.c_float]
        self.L.de_rotate565a8(src, w, w, dst, D, D, 0.0, 1.0)
        a = lambda x, y: dst[D * D * 2 + y * D + x]
        c = lambda x, y: dst[(y * D + x) * 2] | dst[(y * D + x) * 2 + 1] << 8
        self.assertEqual(a(52, 52), 255)
        self.assertEqual(a(2, 2), 0)                                          # the 2 px border: clear
        self.assertEqual(c(30, 52), 0xF800)                                   # no dark fringe from the clear edge
        self.L.de_rotate565a8(src, w, w, dst, D, D, 3.0, 1.0)
        self.assertGreater(a(52, 52), 250)
        self.assertNotEqual(bytes(dst[D * D * 2:]), bytes((ctypes.c_uint8 * (D * D))()))


class Wiring(unittest.TestCase):
    def test_hold_enters_and_plays_music_down_once(self):
        cb = fn(NAV, "static void tile_edit_cb(lv_event_t *e)")
        self.assertIn("if (c == LV_EVENT_LONG_PRESSED) {", cb)
        self.assertIn("drawer_edit_begin();", cb)
        begin = fn(NAV, "static void drawer_edit_begin(void)")
        self.assertIn("if (s_de.on) return;", begin)                          # once: a second hold plays nothing
        self.assertEqual(begin.count('haptic_play_named("music.down")'), 1)
        self.assertEqual(NAV.count('haptic_play_named("music.down")'), 1)
        self.assertIn("lv_obj_add_event_cb(t, tile_edit_cb, LV_EVENT_LONG_PRESSED", NAV)
        self.assertIn("tile_edit_hook(t, i);", fn(NAV, "static lv_obj_t *icon_tile(int i"))

    def test_taps_ignored_while_wiggling(self):
        self.assertIn("if (drawer_editing()) return;", fn(NAV, "static void tile_cb(lv_event_t *e)"))
        self.assertIn("lv_obj_add_flag(s_tile_img[id], UI_PRESS_OWN_HAPTIC);", fn(NAV, "static void drawer_edit_begin(void)"))   # no tick

    def test_never_rotated_live(self):
        for f in ("drawer_edit_begin", "de_tick", "de_lift", "de_follow", "de_show"):
            body = fn(NAV, f"static void {f}(")
            self.assertNotIn("transform_rotation", body)
            self.assertNotIn("set_style_transform_scale(t, LV", body)
        self.assertIn("lv_obj_set_style_transform_scale(s_tile_img[id], 256, 0);", fn(NAV, "static void de_lift(int id)"))

    def test_icon_and_name_one_unit(self):   # owner, 7:33 PM: "as if they were vibrating together"; 8:25 PM "wiggle more"
        tile = fn(NAV, "static lv_obj_t *icon_tile(int i")
        self.assertIn("lv_obj_t *t = lv_image_create(u);", tile)
        self.assertIn("lv_obj_t *l = drawer_label(u, name);", tile)
        self.assertIn("s_tile_unit[i] = u;", tile)
        self.assertIn("lv_snapshot_take(l, LV_COLOR_FORMAT_ARGB8888)", fn(NAV, "static uint8_t *de_compose(int id)"))   # its name
        show = fn(NAV, "static void de_show(int id, int k, int sway)")
        self.assertIn("lv_obj_set_style_translate_x(f, sway, 0);", show)   # side to side only
        self.assertNotIn("translate_y", show)
        self.assertIn("unit_at(s_tile_unit[id], cx, cy);", fn(NAV, "static void tile_put(int id, int slot)"))   # moves as one

    def test_order_kept(self):
        self.assertIn('nvs_set_str(n, "drawer_order", out);', fn(NAV, "static void drawer_order_save(void)"))
        self.assertIn('nvs_get_str(n, "drawer_order", saved, &len)', fn(NAV, "static void drawer_order_load(void)"))
        self.assertIn("drawer_order_load();", fn(NAV, "static void build_apps(void)"))
        self.assertIn("drawer_order_save();", fn(NAV, "static void drawer_edit_end(void)"))

    def test_done_button_and_closing_exit(self):
        self.assertIn("if (drawer_editing()) { drawer_edit_end(); return; }", fn(NAV, "static void incog_cb(lv_event_t *e)"))
        pill = fn(NAV, "static void de_pill_show(void)")   # its own pill, over the page (owner, 7:33 PM: "there's no done button")
        self.assertIn('label(s_de_done, &inter_regular_28, 0x000001, "Done")', pill)
        self.assertIn("lv_obj_move_foreground(s_de_done);", pill)
        self.assertIn("s_de_done = box(s_apps,", pill)                      # not in the scrolling page
        self.assertIn("lv_obj_add_event_cb(s_de_done, de_done_cb, LV_EVENT_CLICKED, NULL);", pill)
        self.assertIn("if (nav_drawer_edit_button()) break;", MAIN[MAIN.index("case EV_BTN_NOTE:"):][:400])
        self.assertIn("drawer_edit_end();", fn(NAV, "static void panel_closed(lv_anim_t *a)"))
        self.assertIn("drawer_edit_end();", fn(NAV, "static void apply_sheet(int which, float v)"))
        self.assertIn("de_free_frames();", fn(NAV, "static void drawer_edit_end(void)"))   # the frames back to PSRAM


if __name__ == "__main__":
    unittest.main()


class TiltsAlwaysFit(unittest.TestCase):
    """Owner 22 Dec 10:27 PM: "icons are going up and down instead of wiggling left and right". The log: "1 tilts a
    unit, PSRAM 1014 KB free": no tilt fitted, only the bob moved. The pal's frames are lent while the drawer covers
    it, the tilts are sized after they went, there's no bob, and a sway side to side only if still nothing fits."""

    def test_pal_lent_then_sized(self):
        begin = fn(NAV, "static void drawer_edit_begin(void)")
        self.assertIn("arena_lend(SPR_LEND_DRAWER, true);", begin)
        self.assertNotIn("de_levels_for", begin)
        tick = fn(NAV, "static void de_tick(lv_timer_t *tm)")
        self.assertIn("sprites_frames_released()", tick)
        self.assertLess(tick.index("de_levels_for"), tick.index("de_make_some(2);"))
        self.assertIn("arena_lend(SPR_LEND_DRAWER, false);", fn(NAV, "static void drawer_edit_end(void)"))

    def test_seven_apps_get_three_tilts_with_the_pal_lent(self):
        frame = 136 * 152 * 3
        free_after = (1014 + 860) * 1024        # 22 Dec 10:27 PM's free PSRAM plus the pal's two 434 KB frames
        keep = 512 * 1024
        self.assertGreaterEqual((free_after - keep) // (7 * frame), 3)
        self.assertIn("#define DE_PSRAM_KEEP (512 * 1024)", (FW / "drawer_edit_logic.h").read_text())

    def test_no_bob(self):
        self.assertNotIn("de_bob", NAV)
        self.assertNotIn("ph_bob", NAV)
