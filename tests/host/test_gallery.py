"""The Gallery app (owner, 22 Dec 5:40 PM "Ship it"): every voice drawing kept on the SD card with a thumbnail made
once; a drawer sheet with 3 square tiles across and no gaps, newest first; a tap dips, ticks once and opens full
screen, where a swipe sideways moves to the next or previous drawing."""
import ctypes
import pathlib
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
G = (FW / "gallery.c").read_text()
NAV = (FW / "nav.c").read_text()
DRAW = (FW / "draw.c").read_text()


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "g.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "gallery_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))

    def test_no_gaps(self):
        h = (FW / "gallery_logic.h").read_text()
        self.assertIn("#define GALLERY_TILE   155", h)
        # tile x = 0, 155, 310: edge to edge across the 466 px glass
        self.assertIn("(i % GALLERY_COLS) * GALLERY_TILE", h)
        xs = [(i % 3) * 155 for i in range(6)]
        self.assertEqual(xs[:3], [0, 155, 310])
        self.assertEqual(310 + 155, 465)

    def window(self, y, n, ahead=1):
        f, l = ctypes.c_int(), ctypes.c_int()
        ok = self.lib.gallery_window(y, 466, n, ahead, ctypes.byref(f), ctypes.byref(l))
        return (f.value, l.value) if ok else None

    def test_only_visible_rows_and_one_more(self):
        self.assertIsNone(self.window(0, 0))
        self.assertEqual(self.window(0, 60), (0, 11))       # rows 0-2 in view (96 + 3 x 155 > 466) + one ahead
        f, l = self.window(155 * 10, 120)
        self.assertEqual(f % 3, 0)
        self.assertLessEqual(l - f + 1, 6 * 3)               # never more than the view and a row each way
        self.assertEqual(self.window(0, 4), (0, 3))

    def test_rows_ahead_have_a_limit(self):
        """nothing open, no call: two rows each way, and never more than 8 rows (24 thumbnails) wherever it is"""
        self.assertEqual(self.window(0, 240, 2), (0, 23))            # just opened: the rest of the 8 goes below
        self.assertEqual(self.window(0, 10, 2), (0, 9))
        for y in range(0, 155 * 80 - 300, 31):
            f, l = self.window(y, 240, 2)
            f1, l1 = self.window(y, 240, 1)
            self.assertLessEqual(l - f + 1, 24)
            self.assertTrue(f <= f1 and l >= l1, y)                   # always at least the busy window

    def test_ids(self):
        self.lib.gallery_id_of.restype = ctypes.c_long
        self.assertEqual(self.lib.gallery_id_of(b"00000012.jpg", b".jpg"), 12)
        self.assertEqual(self.lib.gallery_id_of(b"00000012.thm", b".jpg"), -1)
        self.assertEqual(self.lib.gallery_id_of(b"12.jpg", b".jpg"), -1)
        self.assertEqual(self.lib.gallery_id_of(b"0000001x.jpg", b".jpg"), -1)

    def test_dots(self):
        f, k = ctypes.c_int(), ctypes.c_int()
        self.lib.gallery_dots(30, 29, ctypes.byref(f), ctypes.byref(k))
        self.assertEqual((f.value, k.value), (21, 9))
        self.lib.gallery_dots(4, 2, ctypes.byref(f), ctypes.byref(k))
        self.assertEqual((f.value, k.value), (0, 4))


class Presence(unittest.TestCase):
    def test_in_the_drawer(self):
        self.assertIn('icon_tile(TILE_GALLERY, APPS_COL(1), APPS_ROW(2) + APPS_GRID_Y, &icon_gallery, "Gallery");', NAV)
        self.assertIn("case TILE_GALLERY: gallery_open_panel(); break;", NAV)
        self.assertIn("&s_gallery, &s_pick,", NAV)   # a shared sheet: up from the bottom, a pull down goes home
        self.assertIn("if (s_gallery && a->var == s_gallery) gallery_hidden();", NAV)
        cm = (FW / "CMakeLists.txt").read_text()
        for f in ("gallery.c", "gallery_logic.c", "icons_z.c"):   # its icon deflated in icons_z.c (27 Dec)
            self.assertIn(f'"{f}"', cm)
        icon = (FW / "icon_gallery.c").read_text()
        self.assertIn(".w = 100, .h = 100", icon)   # baked by make_drawer_icons.py from the Lucide glyph
        self.assertIn('"gallery": "icon_gallery.c"', (ROOT / "tools" / "make_drawer_icons.py").read_text())

    def test_title_and_fade(self):
        self.assertIn('lv_label_set_text(t, "Gallery");', G)
        self.assertIn("lv_obj_set_style_bg_grad_opa(fade, LV_OPA_TRANSP, 0);", G)


class VoiceDrawingFirst(unittest.TestCase):
    def test_saved_drawings_go_in(self):
        self.assertIn("gallery_add(p, name);", DRAW)
        i = DRAW.index("gallery_add(p, name);")
        self.assertLess(DRAW.index("if (rename(tmp, p) != 0)"), i)   # only a whole, saved picture
        add = body(G, "uint32_t gallery_add(const char *jpg_path, const char *name)")
        self.assertIn("memmove(s_items + 1, s_items, s_n * sizeof(s_items[0]));", add)   # at the front: newest first
        self.assertIn("s_items[0] = (gitem_t){ .id = id, .at = at };", add)
        self.assertIn("uint32_t id = s_next_id++;", add)
        self.assertIn("return x->id < y->id ? 1 : x->id > y->id ? -1 : 0;", G)   # the index: highest number first


class ThumbsOnce(unittest.TestCase):
    def test_made_once(self):
        self.assertEqual(G.count("thumb_make("), 3)   # its definition, gallery_add, and a missing .thm (made then saved)
        get = body(G, "static uint16_t *thumb_get(uint32_t id)")
        self.assertLess(get.index('".thm"'), get.index("thumb_make("))   # the saved one first
        self.assertIn("write_all(p, px, GALLERY_THUMB_BYTES);", get)
        add = body(G, "uint32_t gallery_add(const char *jpg_path, const char *name)")
        self.assertIn("write_all(p, px, GALLERY_THUMB_BYTES);", add)
        # never scaled per frame: tiles show the thumbnail 1:1
        self.assertNotIn("lv_image_set_scale(t", G)


class TapAndSwipe(unittest.TestCase):
    def test_tap_buzzes_once(self):
        cb = body(G, "static void tile_cb(lv_event_t *e)")
        self.assertEqual(cb.count("ui_haptic_tap();"), 1)
        self.assertNotIn("haptic_play", G)
        self.assertIn("tile_dip(t, true);", cb); self.assertIn("#define DIP_W (GALLERY_TILE * 92 / 100)", G)
        dip = G[G.index("static void dip_draw("):G.index("static void tile_dip(")]
        self.assertIn("DIP_W, DIP_R)", dip); self.assertIn("d.width = 3;", dip)          # its own round corners: LVGL scales a picture without (30 Dec)
        self.assertNotIn("transform_scale", G)
        self.assertIn("if (lv_indev_get_scroll_obj(lv_indev_active())) return;", cb)   # a scroll isn't a tap

    def test_swipe_moves(self):
        v = body(G, "static void view_event_cb(lv_event_t *e)")
        self.assertIn("page_begin(p);", v)                                   # sideways: the shared pager feel
        self.assertNotIn("LV_DIR_LEFT", v)
        self.assertIn("if (d == LV_DIR_TOP) view_close();", v)
        self.assertIn("if (c == LV_EVENT_SHORT_CLICKED) { if (!s_dragged && !voicechat_bar_home()) view_close(); return; }", v)   # (not after a drag)

    def test_full_screen_never_black(self):
        show = body(G, "static void view_show(int i)   //")
        self.assertIn("lv_image_set_src(s_vimg, &s_tdsc[i]);", show)
        self.assertIn("#define PILL_MS   2000", G)


class Memory(unittest.TestCase):
    def test_given_back(self):
        hid = body(G, "void gallery_hidden(void)")
        self.assertIn("for (int i = 0; i < s_tiles; i++) drop_thumb(i);", hid)
        self.assertIn("view_close();", hid)
        self.assertIn("camcards_release(true);", body(NAV, "static void gallery_open_panel(void)   //"))


if __name__ == "__main__":
    unittest.main()


class SmootherGrow(unittest.TestCase):   # owner, 22 Dec 7:33 PM: "expand animation in gallery needs to be smoother"
    def test_no_decode_while_growing_and_nearest_while_moving(self):
        g = (FW / "gallery.c").read_text()
        grow = g[g.index("static void grow_from(lv_obj_t *tile)\n{"):]
        grow = grow[:grow.index("\n}\n")]
        self.assertIn("lv_image_set_antialias(s_vimg, false);", grow)
        self.assertIn("lv_anim_set_completed_cb(&an, grow_done);", grow)
        done = g[g.index("static void grow_done(lv_anim_t *a)"):]
        done = done[:done.index("\n}\n")]
        self.assertIn("lv_image_set_antialias(s_vimg, true);", done)
        self.assertIn("xTaskNotifyGive(s_task);", done)
        self.assertIn('use_log("gallery: grow %.1f fps', done)
        self.assertIn("if (s_task && !s_growing && !s_hold_full) xTaskNotifyGive(s_task);", g)


class SwipeDownFollowsTheFinger(unittest.TestCase):   # owner, 22 Dec 8:47 PM: "swiping down ... is super janky"
    def test_drag_moves_only_and_settles(self):
        g = (FW / "gallery.c").read_text()
        cb = g[g.index("static void view_event_cb(lv_event_t *e)"):]
        cb = cb[:cb.index("\n}\n")]
        self.assertIn("lv_obj_set_style_translate_y(s_vimg, dy, 0);", cb)          # 1:1
        press = cb[cb.index("if (c == LV_EVENT_PRESSING && s_vimg) {"):cb.index("if ((c == LV_EVENT_RELEASED")]
        self.assertNotIn("set_scale", press)                                       # never scaled while it follows
        self.assertNotIn("bg_opa", press)                                          # the background holds still
        rel = g[g.index("static void drag_release(void)"):]
        rel = rel[:rel.index("\n}\n")]
        self.assertIn("lv_anim_set_exec_cb(&a, shrink_exec);", rel)                # into its tile
        self.assertIn("lv_anim_set_exec_cb(&a, back_exec);", rel)                  # or back full screen
        self.assertIn('use_log("gallery: drag %.1f fps', g)
        self.assertIn("int side = gallery_full_side(room_free, big);", g)                     # shown 1:1 when there's room (test_gallery_grow_room)
        self.assertIn("if (c == LV_EVENT_SHORT_CLICKED) { if (!s_dragged && !voicechat_bar_home()) view_close(); return; }", cb)


class SharedPager(unittest.TestCase):
    """Owner 22 Dec 10:29 PM: "the same swipe technology as like music ... the drag follows my finger and the carousel
    indicators are a series of dots if it's not selected, and an elongated oval if it is selected"."""

    def test_follows_the_finger_on_ui_drag(self):
        self.assertIn("ui_drag_begin(&s_pg, p.x);", body(G, "static void page_begin(lv_point_t p)"))
        v = body(G, "static void view_event_cb(lv_event_t *e)")
        self.assertIn("ui_drag_move(&s_pg, p.x)", v)                          # on the shared carousel since 23 Dec (test_carousel)
        self.assertIn("ui_carousel_follow(", v)                               # the ends stretch

    def test_neighbour_never_black(self):
        self.assertIn("lv_image_set_src(im, &s_tdsc[i]);", body(G, "static lv_obj_t *side_make(int i, int at)"))

    def test_shared_dots(self):
        d = body(G, "static void view_dots(void)")
        self.assertIn("ui_dots_create(s_view, k)", d)
        self.assertIn("ui_dots_set(s_dots, s_cur - f);", d)
        self.assertNotIn("lv_obj_set_size(d, 8, 8)", G)

    def test_page_fps_logged(self):
        self.assertIn('"gallery: page %.1f fps', G)


class GrowByHand(unittest.TestCase):
    """22 Dec: the grow ran 19-21 fps (~50 ms a frame in LVGL's scaling). It's drawn by hand into one full-screen
    picture (nearest pixel, a column map), only the rows it touches sent, and the full picture waits for the landing."""

    def test_hand_drawn(self):
        e = body(G, "static void grow_exec(void *o, int32_t v)   //")
        self.assertIn("grow_paint(s_cur, &r);", e)
        p = body(G, "static void grow_paint(int i, const lv_area_t *r)")
        self.assertIn("d[x] = sr[xmap[x]];", p)
        self.assertIn("lv_obj_invalidate_area(s_vimg, &u);", p)
        self.assertIn("bigbuf_get_if_room(466 * 466 * 2, PSRAM_ROOM_SPARE)", body(G, "static void grow_from(lv_obj_t *tile)"))   # zeroed: black (a frame block, 26 Dec)
        self.assertIn("grow_free();", body(G, "static void grow_done(lv_anim_t *a)"))
        self.assertIn("grow_free();", body(G, "static void view_close(void)"))

    def test_full_picture_waits_for_the_landing(self):
        self.assertIn("!s_hold_full) xTaskNotifyGive(s_task);", body(G, "static void view_show(int i)   //"))
        cb = body(G, "static void tile_cb(lv_event_t *e)")
        self.assertLess(cb.index("s_hold_full = s_thumb[i] != NULL;"), cb.index("view_show(i);"))


class SwipeDownOnUiDrag(unittest.TestCase):
    def test_shared_drag_and_flick(self):   # coordinator 22 Dec: the swipe down on the shared library too
        v = body(G, "static void view_event_cb(lv_event_t *e)")
        self.assertIn("ui_drag_begin(&s_dg, p.y);", v)
        self.assertIn("dy = ui_drag_move(&s_dg, p.y);", v)
        self.assertIn("ui_drag_past_half((float)s_drag_from.y, ui_drag_velocity(&s_dg), 2.0f * DRAG_CLOSE_PX)", body(G, "static void drag_release(void)"))
