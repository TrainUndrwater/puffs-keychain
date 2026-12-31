"""The media bubble in Messages (owner OK'd it 22 Dec, 7:02 AM: "Looks good. Go ahead and push it."; 8:22 AM: "Can you
make it a message bubble? ... the surface area difference between a small circle and a full-ass message bubble"). A
drawing or a camera clip fills a Puffs message bubble at its widest (CHAT_BUBBLE_MAX, 366 px) with its corners
(s_bubble_r), 4:3 (366 x 274), left like a Puffs bubble, with no box, header or words; a badge in its bottom-right corner
says what it is; a small spinner sits in the dark bubble while it loads; a tap opens it full screen; a new drawing opens
full screen once by itself. The corners are baked into the picture (no clip_corner or mask), in four parts (22 Dec
10:22 AM: one 304 KB block didn't fit in a call): the top and bottom corner rows RGB565A8, the middle two plain RGB565,
217 KB, the largest 78 KB. A camera still is made with a box filter from the 352 px source, which is freed at once; a
drawing is decoded row by row straight into the parts. The picture maths runs here as compiled C."""
import ctypes
import math
import pathlib
import re
import subprocess
import tempfile
import unittest

HERE = pathlib.Path(__file__).resolve().parent
FW = HERE.parents[1] / "firmware" / "main"
read = lambda n: (FW / n).read_text()
W, H = 366, 274
T, UP = 13, 24          # the tail: out past the side, and where it leaves it (nav.c CHAT_TAIL_OUT, CHAT_TAIL_UP)
IW = T + W              # the picture, with the tail's columns


class Pic(ctypes.Structure):   # cam_alert_logic.h media_pic_t
    _fields_ = [("p", ctypes.c_void_p * 4)]


class Part(ctypes.Structure):   # media_part_t
    _fields_ = [("x", ctypes.c_int), ("y", ctypes.c_int), ("w", ctypes.c_int), ("h", ctypes.c_int), ("alpha", ctypes.c_bool)]


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


def lib(*files):
    d = tempfile.mkdtemp()
    so = pathlib.Path(d) / "l.so"
    subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-fsanitize=undefined", "-I", str(FW), *[str(FW / f) for f in files], "-o", str(so)], check=True)
    return ctypes.CDLL(str(so))


def define(src, name):
    m = re.search(r"#define %s\s+(.+?)(\s+//.*)?$" % name, src, re.M)
    return m.group(1).strip()


def text_bubble():   # a Puffs text bubble's widest and its corner radius, worked out as nav.c does
    n = read("nav.c")
    assert define(n, "CHAT_BUBBLE_MAX") == "((CHAT_COL_W - CHAT_MIC_ROOM) * 95 / 100)"
    widest = (int(define(n, "CHAT_COL_W")) - int(define(n, "CHAT_MIC_ROOM"))) * 95 // 100
    assert "#define CHAT_FONT_BASE  inter_regular_26" in n
    assert "s_bubble_r = (lv_font_get_line_height(&s_chat_font) + 2 * CHAT_PAD_V + 1) / 2;" in n
    line_h = int(re.search(r"\.line_height = (\d+),", read("inter_regular_26.c")).group(1))
    return widest, (line_h + 2 * int(define(n, "CHAT_PAD_V")) + 1) // 2


class Picture(unittest.TestCase):
    S = 352

    @classmethod
    def setUpClass(cls):
        cls.L = lib("cam_alert_logic.c")
        cls.L.media_bubble_alpha.restype = ctypes.c_uint8
        cls.L.bubble_tail_inside.restype = ctypes.c_bool
        cls.L.bubble_tail_inside.argtypes = [ctypes.c_float] * 6
        cls.R = text_bubble()[1]

        L = cls.L
        L.media_part.restype = Part
        L.media_part_bytes.restype = ctypes.c_size_t
        L.media_part_bytes.argtypes = [Part]
        L.media_pic_bytes.restype = L.media_pic_largest.restype = ctypes.c_size_t
        L.media_pic_alloc.restype = L.media_pic_ok.restype = ctypes.c_bool

    def a(self, x, y):
        return self.L.media_bubble_alpha(x, y, IW, H, self.R, T, UP)

    def parts(self):
        return [self.L.media_part(i, IW, H, self.R, T) for i in range(4)]

    def whole(self, m):   # the four parts put back together: the full RGB565 plane and alpha (-1: no part there)
        rgb, alpha = [-1] * (IW * H), [-1] * (IW * H)
        for i, q in enumerate(self.parts()):
            b = ctypes.string_at(m.p[i], self.L.media_part_bytes(q))
            px = memoryview(b[:q.w * q.h * 2]).cast("H")
            for y in range(q.h):
                for x in range(q.w):
                    rgb[(q.y + y) * IW + q.x + x] = px[y * q.w + x]
                    alpha[(q.y + y) * IW + q.x + x] = b[q.w * q.h * 2 + y * q.w + x] if q.alpha else 255
        return rgb, alpha

    def make(self, src):
        m = Pic()
        self.assertTrue(self.L.media_pic_alloc(ctypes.byref(m), IW, H, self.R, T))
        self.L.media_pic_make(ctypes.byref(m), IW, H, self.R, T, UP, src, self.S)
        rgb, alpha = self.whole(m)
        self.L.media_pic_free(ctypes.byref(m))
        self.assertEqual(list(m.p), [None] * 4)
        return rgb, alpha

    def test_parts(self):   # the corner rows with alpha, the middle plain, and nothing that's never drawn
        q = [(p.x, p.y, p.w, p.h, p.alpha) for p in self.parts()]
        self.assertEqual(q, [(T, 0, W, 28, True), (T, 28, W, 109, False), (T, 137, W, 109, False), (0, H - 28, IW, 28, True)])
        self.assertEqual(sum(p[3] for p in q), H)
        self.assertLessEqual(UP, self.R)   # the tail is in the bottom part: the middle ones need no tail columns
        for y in range(self.R, H - self.R):
            self.assertEqual(self.a(T, y), 255)       # the middle's edges are straight: no alpha needed there
            self.assertEqual(self.a(T - 1, y), 0)     # nor columns for the tail
        self.assertEqual(self.L.media_pic_bytes(IW, H, self.R, T), 222156)     # 217 KB (one block was 311,538: 304 KB)
        self.assertEqual(self.L.media_pic_largest(IW, H, self.R, T), 79788)    # the largest block 78 KB

    def test_all_or_none(self):
        m = Pic()
        self.assertTrue(self.L.media_pic_alloc(ctypes.byref(m), IW, H, self.R, T))
        self.assertTrue(self.L.media_pic_ok(ctypes.byref(m)))
        self.L.media_pic_free(ctypes.byref(m))
        self.assertFalse(self.L.media_pic_ok(ctypes.byref(m)))
        self.L.media_pic_free(ctypes.byref(m))   # twice is fine
        src = read("cam_alert_logic.c")
        self.assertIn("if (!(m->p[k] = part_alloc(media_part_bytes(media_part(k, iw, h, r, tail))))) { media_pic_free(m); return false; }", src)

    def test_size(self):
        h = read("cam_alert_logic.h")
        self.assertIn("#define MEDIA_BUBBLE_W 366", h)
        self.assertIn("#define MEDIA_BUBBLE_H 274", h)
        self.assertIn("#define MEDIA_BUBBLE_TAIL 13", h)
        self.assertIn("#define MEDIA_BUBBLE_IW (MEDIA_BUBBLE_TAIL + MEDIA_BUBBLE_W)", h)
        self.assertEqual(W * 3 // 4, H)   # 4:3
        self.assertNotIn("MEDIA_BUBBLE_BYTES", h + read("nav.c") + read("draw.c"))   # never one block again
        self.assertIn("#define MEDIA_PARTS 4", h)

    def test_rounded_corners_in_the_alpha(self):
        a, R = self.a, self.R
        self.assertEqual(R, 28)
        self.assertEqual(a(T + W // 2, H // 2), 255)
        for x, y in ((T, 0), (IW - 1, 0), (IW - 1, H - 1), (T + 4, 4), (0, 0), (0, H // 2)):
            self.assertEqual(a(x, y), 0)          # the three round corners are out, and the tail's columns above it
        for x, y in ((T, H // 2), (IW - 1, H // 2), (T + W // 2, 0), (T + W // 2, H - 1), (T + R, 0), (T, R)):
            self.assertEqual(a(x, y), 255)        # the straight edges are in, right to the edge
        self.assertEqual(a(T + 2, 10), a(IW - 3, H - 11))   # the top-left and bottom-right corners alike
        edge = [a(x, y) for y in range(H) for x in range(T, IW)]
        self.assertTrue(any(0 < v < 255 for v in edge))   # anti-aliased, not a hard step

    def test_tail_is_a_replys(self):   # the bottom-left corner squared off and the horn out to the left, as nav.c's tails
        a, R = self.a, self.R
        self.assertEqual(a(T, H - 1), 255)        # the corner, filled in by the tail
        self.assertEqual(a(T + 3, H - 3), 255)
        self.assertGreater(a(1, H - 1), 0)        # the tip, 13 px out at the very bottom
        self.assertEqual(a(1, H - 20), 0)         # but not up the side: the swoosh curves in
        self.assertEqual(a(0, H - 30), 0)         # nothing above where it leaves the side
        tip = sum(a(x, y) for y in range(H - R, H) for x in range(T)) / 255
        L = self.L   # the horn's area as nav.c's tail shape (lap 1), sampled the same way
        want = sum(L.bubble_tail_inside(T - (x + (i + .5) / 4), H - (y + (j + .5) / 4), R, T, UP, 1.0)
                   for y in range(H - R, H) for x in range(T) for j in range(4) for i in range(4)) / 16
        self.assertLess(abs(tip - want), 1.5)
        self.assertGreater(tip, 40)

    def test_box_filter_and_centre_crop(self):
        S = self.S
        flat = (ctypes.c_uint16 * (S * S))(*([0x1234] * (S * S)))
        rgb, alpha = self.make(flat)
        self.assertEqual(rgb[100 * IW + 100], 0x1234)   # a flat picture stays that colour
        self.assertEqual(rgb[IW - 1], 0)                # outside the corner: black, never read
        self.assertEqual(alpha[100 * IW + 100], 255)
        self.assertEqual(alpha[IW - 1], 0)
        self.assertEqual(rgb[100 * IW + 0], -1)         # the tail's columns beside the middle: not kept at all
        half = (ctypes.c_uint16 * (S * S))(*[(0xFFFF if (i % S) < S // 2 else 0) for i in range(S * S)])
        rgb, _ = self.make(half)
        self.assertEqual(rgb[100 * IW + 40], 0xFFFF)
        self.assertEqual(rgb[100 * IW + 300], 0)
        # bands top to bottom: the source's top and bottom rows are cropped away, the middle kept unstretched
        rows = (ctypes.c_uint16 * (S * S))(*[(0xF800 if i // S < 44 else 0x07E0 if i // S < S - 44 else 0x001F) for i in range(S * S)])
        rgb, _ = self.make(rows)
        self.assertEqual(rgb[1 * IW + IW // 2], 0x07E0)
        self.assertEqual(rgb[(H - 2) * IW + IW // 2], 0x07E0)

    def test_round_in_place(self):   # a drawing: its rows put straight into the parts, the corners' alpha made where it lies
        m = Pic()
        self.assertTrue(self.L.media_pic_alloc(ctypes.byref(m), IW, H, self.R, T))
        line = (ctypes.c_uint16 * IW)(*([0x5555] * IW))
        for y in range(H):
            self.L.media_pic_put_row(ctypes.byref(m), IW, H, self.R, T, y, line)
        self.L.media_pic_round(ctypes.byref(m), IW, H, self.R, T, UP)
        rgb, alpha = self.whole(m)
        self.L.media_pic_free(ctypes.byref(m))
        self.assertEqual(rgb[T], 0)                    # the top-left corner's outside, blacked
        self.assertEqual(rgb[100 * IW + 100], 0x5555)
        self.assertEqual(rgb[5 * IW + 100], 0x5555)    # the top part's inside
        self.assertEqual(alpha[T], 0)
        self.assertEqual(alpha[100 * IW + 100], 255)
        for y in range(H):   # the alpha agrees with the whole shape everywhere it's kept
            for x in (T, T + 3, IW - 1, IW // 2):
                if alpha[y * IW + x] >= 0:
                    self.assertEqual(alpha[y * IW + x], self.a(x, y), (x, y))

    def test_fold_lands_on_the_bubble(self):   # the picture with its tail
        self.L.cam_fold_at.argtypes = [ctypes.c_float, ctypes.c_int, ctypes.c_int] + [ctypes.POINTER(ctypes.c_int)] * 3
        x, y, h = ctypes.c_int(), ctypes.c_int(), ctypes.c_int()
        self.assertEqual(self.L.cam_fold_at(1.0, 140, 300, x, y, h), IW)
        self.assertEqual((h.value, x.value, y.value), (H, 140 - IW // 2, 300 - H // 2))
        self.assertIn("*cx = a.x1 - CHAT_TAIL_OUT + CAMCARD_IW / 2;", read("nav.c"))


class Tails(unittest.TestCase):   # owner, 22 Dec 8:58 AM: "do message tails ... in line with the other messages"
    N = read("nav.c")

    def test_one_shape_for_every_tail(self):
        n = self.N
        self.assertIn("#define CHAT_TAIL_OUT   13", n)
        self.assertIn("#define CHAT_TAIL_UP    24", n)
        self.assertIn("static bool tail_inside(float x, float y, float r) { return bubble_tail_inside(x, y, r, CHAT_TAIL_OUT, CHAT_TAIL_UP, s_tail_lap); }", n)
        self.assertIn('_Static_assert(MEDIA_BUBBLE_TAIL == CHAT_TAIL_OUT, "the media bubble\'s tail is a reply\'s");', n)
        self.assertIn("else lv_obj_align(tail, LV_ALIGN_BOTTOM_LEFT, -CHAT_TAIL_OUT, 0);", body(n, "static lv_obj_t *bubble(const char *text, bool you)"))

    def test_media_bubble_tail(self):
        n = self.N
        self.assertIn("media_pic_make(m, CAMCARD_IW, CAMCARD_H, s_bubble_r, CHAT_TAIL_OUT, CHAT_TAIL_UP, src, CAMCARD_SRC_PX);", body(n, "static bool camcard_bubble(uint16_t *src, media_pic_t *m)"))
        self.assertIn("media_pic_round(pic, CAMCARD_IW, CAMCARD_H, s_bubble_r, CHAT_TAIL_OUT, CHAT_TAIL_UP);", body(n, "bool nav_chat_drawing_bind("))
        c = body(n, "static bool card_make(")
        self.assertIn("const lv_image_dsc_t *pt = nav_tail(CAMCARD_DARK, s_bubble_r, true);", c)   # the dark bubble's, before the picture
        self.assertIn("lv_obj_align(ptail, LV_ALIGN_BOTTOM_LEFT, -CHAT_TAIL_OUT, 0);", c)          # where a reply's is
        self.assertIn("lv_obj_set_pos(im, -CHAT_TAIL_OUT, 0);", c)                                 # the picture runs into it
        self.assertLess(c.index("lv_obj_t *ptail = lv_image_create(c);"), c.index("lv_obj_t *clip = box("))   # behind the bubble
        self.assertLess(c.index("lv_obj_t *im = box(c, CAMCARD_IW, CAMCARD_H, 0, 0);"), c.index("lv_obj_t *badge = box("))     # the badge on top, inside
        self.assertIn("lv_obj_set_pos(part[i], q.x, q.y);", c)   # each part where it sits in the picture
        self.assertIn("lv_obj_add_flag(s_camcards[k].ptail, LV_OBJ_FLAG_HIDDEN);", body(n, "static void camcard_take(int k, media_pic_t *m)"))
        self.assertIn("lv_obj_remove_flag(s_camcards[k].ptail, LV_OBJ_FLAG_HIDDEN);", body(n, "static void camcard_drop_px(int k)"))
        self.assertIn("nav_tail(CHAT_C_PAL, s_bubble_r, true);", body(n, "static void camcard_fail_look(int k, bool fail, const char *words)"))   # a failure's: white
        for f in ("static void camcard_take(int k, media_pic_t *m)", "static bool card_make("):
            self.assertNotIn("clip_corner", body(n, f))   # nothing clipped per frame: the shape is baked
        self.assertIn("media_pic_alloc(m, MEDIA_BUBBLE_IW, MEDIA_BUBBLE_H, r, MEDIA_BUBBLE_TAIL)", read("draw.c"))
        self.assertIn("camplay_decode_rows(jpg, jn, MEDIA_BUBBLE_IW, MEDIA_BUBBLE_H, put_row, &c);", read("draw.c"))

    def test_weather_card_tail(self):
        f = body(self.N, "static lv_obj_t *chat_card_create(lv_obj_t *row, const char *json)")
        self.assertIn("const lv_image_dsc_t *td = s_tail_frost.data ? &s_tail_frost : NULL;", f)   # frosted, as the card (9:03 AM)
        self.assertIn("lv_obj_align(tail, LV_ALIGN_BOTTOM_LEFT, CHAT_COL_X - CHAT_TAIL_OUT, 0);", f)
        self.assertIn("lv_obj_move_to_index(tail, 0);", f)
        n = self.N   # the same reply tail, the card's tint at its opacity, edge to edge with the corner (lap 0)
        self.assertIn("make_see_through_tail(&s_tail_frost, WEATHER_CARD_TINT, WEATHER_CARD_TINT_A);", n)
        self.assertIn("s_tail_lap = 0;", body(n, "static void make_see_through_tail(lv_image_dsc_t *d, uint32_t rgb, int opa)"))


class SameAsATextBubble(unittest.TestCase):   # owner, 22 Dec 8:22 AM: "a full-ass message bubble"
    N = read("nav.c")

    def test_width_is_the_text_bubbles_widest(self):
        widest, _ = text_bubble()
        self.assertEqual(widest, 366)
        self.assertEqual(int(define(read("cam_alert_logic.h"), "MEDIA_BUBBLE_W")), widest)
        self.assertIn("#define CAMCARD_W      MEDIA_BUBBLE_W", self.N)
        self.assertIn('_Static_assert(CAMCARD_W == CHAT_BUBBLE_MAX, "the media bubble is a text bubble at its widest");', self.N)
        self.assertIn("lv_obj_set_style_max_width(b, CHAT_BUBBLE_MAX, 0);", body(self.N, "static lv_obj_t *bubble(const char *text, bool you)"))

    def test_radius_is_the_text_bubbles(self):
        _, r = text_bubble()
        self.assertEqual(r, 28)
        self.assertIn("box(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT, s_bubble_r, you ? CHAT_C_YOU : CHAT_C_PAL);",
                      body(self.N, "static lv_obj_t *bubble(const char *text, bool you)"))
        # the same s_bubble_r: the dark bubble while it loads, and the corners baked into both pictures
        c = body(self.N, "static bool card_make(const char *id, const char *title, const char *sub, const char *when, bool focus, bool drawing)")
        self.assertIn("lv_obj_t *clip = box(c, CAMCARD_W, CAMCARD_H, s_bubble_r, CAMCARD_DARK);", c)
        self.assertIn("media_pic_make(m, CAMCARD_IW, CAMCARD_H, s_bubble_r, CHAT_TAIL_OUT, CHAT_TAIL_UP, src, CAMCARD_SRC_PX);", body(self.N, "static bool camcard_bubble(uint16_t *src, media_pic_t *m)"))
        self.assertIn("media_pic_round(pic, CAMCARD_IW, CAMCARD_H, s_bubble_r, CHAT_TAIL_OUT, CHAT_TAIL_UP);", body(self.N, "bool nav_chat_drawing_bind("))
        self.assertIn("int r = nav_chat_bubble_r();", body(read("draw.c"), "static void show_card_picture(uint32_t seq)"))   # draw.c's parts the same
        self.assertNotIn("LV_RADIUS_CIRCLE, CAMCARD_DARK", self.N)
        self.assertIn("lv_obj_set_style_radius(clip, s_bubble_r, 0);", body(self.N, "static void camcard_fail_look(int k, bool fail, const char *words)"))


class WeatherCardIsABubble(unittest.TestCase):   # owner, 22 Dec: "the new kind of like weather and drawing icon"
    W = read("weather_card.c")
    N = read("nav.c")

    def test_width_is_the_text_bubbles_widest(self):
        widest, _ = text_bubble()
        self.assertIn("#define CARD_W      MEDIA_BUBBLE_W", self.W)
        self.assertEqual(int(define(read("cam_alert_logic.h"), "MEDIA_BUBBLE_W")), widest)
        self.assertIn('_Static_assert(MEDIA_BUBBLE_W == CHAT_BUBBLE_MAX, "the weather card is a text bubble at its widest");', self.N)
        self.assertIn("lv_obj_set_size(card, CARD_W, LV_SIZE_CONTENT);", self.W)   # height follows what's on it
        # everything fits inside: the days' panel and the top line
        day, pad = int(define(self.W, "DAY_W")), int(define(self.W, "PANEL_PAD_H"))
        self.assertLessEqual(3 * day + 2 * pad, widest - 2 * int(define(self.W, "CARD_PAD_H")))
        self.assertIn('_Static_assert(PANEL_W <= CARD_IN, "the days fit inside the bubble");', self.W)
        self.assertEqual(self.W.count("lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);"), 2)

    def test_radius_and_place_are_the_text_bubbles(self):
        _, r = text_bubble()
        self.assertEqual(r, 28)
        f = body(self.N, "static lv_obj_t *chat_card_create(lv_obj_t *row, const char *json)")
        self.assertIn("weather_card_create(row, json, s_bubble_r);", f)
        self.assertIn("lv_obj_set_x(card, CHAT_COL_X);", f)
        self.assertIn("lv_obj_set_style_radius(card, radius, 0);", body(self.W, "lv_obj_t *weather_card_create(lv_obj_t *parent, const char *json, int radius)"))
        self.assertNotIn("lv_obj_set_style_radius(card, 36, 0);", self.W)
        # every weather card is made through it: a fresh answer and one restored from the history
        self.assertEqual(self.N.count("weather_card_create("), 1)
        self.assertEqual(self.N.count("chat_card_create("), 3)
        # no weather room behind Messages any more (22 Dec 12:00 PM): the card sets nothing on its row
        self.assertNotIn("row_set_room", self.N)
        self.assertNotIn("room_for_card", self.N)


class Bubble(unittest.TestCase):
    N = read("nav.c")
    CARD = body(N, "static bool card_make(const char *id, const char *title, const char *sub, const char *when, bool focus, bool drawing)")

    def test_no_words_box_or_header(self):
        c = self.CARD
        for gone in ('"Drawing"', '"Cameras"', "LV_SYMBOL_IMAGE", "watch_camera_icon", "inter_regular_22", "inter_semibold_22",
                     "0x2C2C2E", "lv_flex", "set_flex_flow", "when, LV_ALIGN", "56, 56"):
            self.assertNotIn(gone, c)
        self.assertEqual(c.count("label("), 2)   # the badge's glyph, and a failed drawing's words (hidden till then)
        self.assertIn("lv_obj_add_flag(words, LV_OBJ_FLAG_HIDDEN);", c)
        for gone in ("CAMCARD_PAD", "CAMCARD_CLIP_H", "mid_show", "CAMCARD_PX", "CAMCARD_RING", "MEDIA_BUBBLE_PX", "DRAW_CARD_PX"):
            self.assertNotIn(gone, self.N)
        self.assertNotIn("watch_camera_icon", read("watch.h") + read("watch.c"))

    def test_left_like_a_puffs_bubble(self):
        self.assertIn("lv_obj_t *c = box(row, CAMCARD_W, CAMCARD_H, 0, 0);", self.CARD)
        self.assertIn("lv_obj_set_x(c, CHAT_COL_X);", self.CARD)
        self.assertIn("#define CHAT_COL_X      40", self.N)

    def test_round_without_a_mask(self):
        for f in ("static void camcard_take(int k, media_pic_t *m)", "static void camcard_drop_px(int k)", "static bool card_make("):
            b = body(self.N, f)
            self.assertNotIn("clip_corner", b)
            self.assertNotIn("lv_draw_mask", b)
        take = body(self.N, "static void camcard_take(int k, media_pic_t *m)")
        self.assertIn(".cf = q.alpha ? LV_COLOR_FORMAT_RGB565A8 : LV_COLOR_FORMAT_RGB565", take)   # plain blits in the middle
        self.assertIn(".w = q.w, .h = q.h, .stride = q.w * 2", take)
        self.assertIn(".data_size = media_part_bytes(q), .data = s_camcards[k].pic.p[i] };", take)
        self.assertIn("if (j != k) camcard_drop_px(j);", take)   # one card's pixels at a time

    def test_source_freed_at_once(self):
        b = body(self.N, "static bool camcard_bubble(uint16_t *src, media_pic_t *m)")
        self.assertIn("heap_caps_free(src);", b)
        self.assertIn("media_pic_alloc(m, CAMCARD_IW, CAMCARD_H, s_bubble_r, CHAT_TAIL_OUT);", b)
        self.assertEqual(self.N.count("s_camcards[k].pic = *m;"), 1)   # every writer goes through camcard_take
        self.assertNotIn("s_camcards[k].px", self.N)
        for f in ("void nav_chat_camera_set(", "void nav_chat_fold_landed(void)"):
            fb = body(self.N, f)
            self.assertIn("camcard_bubble(", fb)
            self.assertIn("camcard_take(k, &m);", fb)
            self.assertIn("media_pic_free(&m);", fb)
        self.assertIn("camcard_take(k, pic);", body(self.N, "bool nav_chat_drawing_bind("))
        for f in ("static void fold_draw_cb(lv_event_t *e)", "static void fold_apply(void *o, int32_t px)"):
            self.assertNotIn("s_camcards[k].pic", body(self.N, f))   # the fold draws its own copy of the frame
            self.assertIn("s_fold_px", body(self.N, f))
        self.assertIn("#define CAMCARD_SRC_PX CAM_STILL_PX", self.N)

    def test_drawing_decoded_straight_into_the_bubble(self):   # the bubble's own parts, row by row: 217 KB at most
        d = read("draw.c")
        s = body(d, "static void show_card_picture(uint32_t seq)")
        self.assertIn("if (!card_pic_alloc(&m, r)) { noroom(seq, r, false); return; }", s)
        self.assertIn("camplay_decode_rows(jpg, jn, MEDIA_BUBBLE_IW, MEDIA_BUBBLE_H, put_row, &c);", s)
        self.assertNotIn("heap_caps_aligned_alloc(", s)
        self.assertIn("media_pic_put_row(c->m, MEDIA_BUBBLE_IW, MEDIA_BUBBLE_H, c->r, MEDIA_BUBBLE_TAIL, y, row);", body(d, "static void put_row(void *ctx, int y, const uint16_t *row)"))
        bind = body(self.N, "bool nav_chat_drawing_bind(")
        self.assertNotIn("heap_caps_aligned_alloc", bind)
        self.assertNotIn("media_pic_alloc", bind)
        self.assertNotIn("camcard_bubble(", bind)
        c = read("camplay.c")
        f = body(c, "static bool decode_crop(const uint8_t *in, int len, uint16_t *px, int side, int rows, draw_row_fn put, void *ctx)")
        self.assertIn("draw_shrink_crop(&sh, rows);", f)
        self.assertIn("if (put) draw_shrink_rows_to(&sh, put, ctx);", f)   # row by row: one line's buffer, not the picture
        self.assertIn("bool camplay_decode_scaled(const uint8_t *in, int len, uint16_t *px, int side) { return camplay_decode_crop(in, len, px, side, side); }", c)

    def test_shrink_crop(self):   # the decoder's rows go straight to the bubble's middle rows, nothing written past them
        L = lib("draw_logic.c")

        class Shrink(ctypes.Structure):
            _fields_ = [(n, ctypes.c_int) for n in ("sw", "sh", "d", "sy", "stride", "y0", "rows")] + \
                       [("acc", ctypes.POINTER(ctypes.c_uint32)), ("out", ctypes.POINTER(ctypes.c_uint16)),
                        ("put", ctypes.c_void_p), ("ctx", ctypes.c_void_p)]   # (draw_logic.h draw_shrink_t, all of it)
        S = 704
        acc = (ctypes.c_uint32 * (W * 4))()
        out = (ctypes.c_uint16 * (W * H + 8))(*([0xBEEF] * (W * H + 8)))
        sh = Shrink()
        L.draw_shrink_init(ctypes.byref(sh), S, S, W, acc, out, W)
        L.draw_shrink_crop(ctypes.byref(sh), H)
        self.assertEqual((sh.y0, sh.rows), ((W - H) // 2, H))
        for y in range(S):   # red at the top, green in the middle, blue at the bottom
            c = (255, 0, 0) if y < 80 else (0, 0, 255) if y >= S - 80 else (0, 255, 0)
            L.draw_shrink_row(ctypes.byref(sh), (ctypes.c_uint8 * (S * 3))(*(c * S)))
        L.draw_shrink_done.restype = ctypes.c_bool
        self.assertTrue(L.draw_shrink_done(ctypes.byref(sh)))
        self.assertEqual(out[0], 0x07E0)
        self.assertEqual(out[(H - 1) * W + W - 1], 0x07E0)
        self.assertEqual(list(out[W * H:]), [0xBEEF] * 8)   # no overrun
        # row by row (the media bubble's parts): one row's room, each kept row handed over with its y from 0
        ROW = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_int, ctypes.POINTER(ctypes.c_uint16))
        got = []
        cb = ROW(lambda ctx, y, row: got.append((y, row[0], row[W - 1])))
        one = (ctypes.c_uint16 * (W + 8))(*([0xBEEF] * (W + 8)))
        sh = Shrink()
        L.draw_shrink_init(ctypes.byref(sh), S, S, W, acc, one, W)
        L.draw_shrink_crop(ctypes.byref(sh), H)
        L.draw_shrink_rows_to(ctypes.byref(sh), cb, None)
        for y in range(S):
            c = (255, 0, 0) if y < 80 else (0, 0, 255) if y >= S - 80 else (0, 255, 0)
            L.draw_shrink_row(ctypes.byref(sh), (ctypes.c_uint8 * (S * 3))(*(c * S)))
        self.assertEqual([g[0] for g in got], list(range(H)))
        self.assertTrue(all(g[1] == g[2] == 0x07E0 for g in got))
        self.assertEqual(list(one[W:]), [0xBEEF] * 8)   # never past its one row

    def test_one_badge_per_type(self):
        c = self.CARD
        self.assertEqual(c.count("lv_obj_t *badge = box("), 1)
        self.assertIn("drawing ? CAMCARD_C_DRAW : CAMCARD_C_PLAY", c)
        self.assertIn("#define CAMCARD_C_DRAW 0xAF52DE", self.N)
        self.assertIn("#define CAMCARD_C_PLAY 0x0A84FF", self.N)
        self.assertIn("drawing ? LV_SYMBOL_EDIT : LV_SYMBOL_PLAY", c)
        self.assertIn("&lv_font_montserrat_22, 0xFFFFFF", c)
        self.assertIn("#define CAMCARD_BADGE  46", self.N)
        self.assertIn("#define CAMCARD_RIM    3", self.N)
        self.assertIn("lv_obj_set_style_border_color(badge, lv_color_black(), 0);", c)
        # in the bottom-right corner, inside the bubble, over the picture
        self.assertIn("lv_obj_set_pos(badge, CAMCARD_W - CAMCARD_BADGE_IN - bd, CAMCARD_H - CAMCARD_BADGE_IN - bd);", c)
        self.assertIn("#define CAMCARD_BADGE_IN 10", self.N)
        self.assertLess(c.index("lv_obj_t *clip = box("), c.index("lv_obj_t *badge = box("))

    def test_spinner_while_loading(self):
        c = self.CARD
        self.assertEqual(c.count("lv_spinner_create("), 1)
        self.assertIn("lv_obj_set_size(spin, CAMCARD_SPIN, CAMCARD_SPIN);", c)
        self.assertIn("#define CAMCARD_SPIN   44", self.N)   # small: only its own square redraws as it turns
        self.assertIn("lv_obj_center(spin);", c)
        self.assertIn("lv_obj_remove_flag(spin, LV_OBJ_FLAG_CLICKABLE);", c)   # a tap on it still reaches the bubble
        self.assertIn("lv_obj_set_style_arc_rounded(spin, true, LV_PART_INDICATOR);", c)
        self.assertLess(c.index("lv_obj_t *clip = box("), c.index("lv_spinner_create("))   # over the dark bubble
        sync = body(self.N, "static void camcard_spin_sync(int k)")
        self.assertIn("s_camcards[k].drawing ? false   // a drawing waits with its tiles", sync)
        self.assertIn("!camcard_px(k) && !s_camcards[k].had_px", sync)
        self.assertIn("camcard_spin_sync(k);", body(self.N, "void nav_chat_drawing_state(const char *id, int state, const char *words)"))
        self.assertIn("camcard_spin_sync(k);", body(self.N, "static void camcard_take(int k, media_pic_t *m)"))   # gone once it's in

    def test_failure_in_a_normal_bubble(self):   # owner, 22 Dec: "can we have this display inside a normal message bubble?"
        st = body(self.N, "void nav_chat_drawing_state(const char *id, int state, const char *words)")
        self.assertIn("camcard_fail_look(k, failed && words && *words, words);", st)
        self.assertNotIn("CAMCARD_FAILED", self.N)
        f = body(self.N, "static void camcard_fail_look(int k, bool fail, const char *words)")
        for s in ("lv_obj_set_style_bg_color(clip, lv_color_hex(CHAT_C_PAL), 0);",   # a Puffs reply's white
                  "lv_obj_set_style_text_color(w, lv_color_hex(CHAT_C_PAL_INK), 0);",   # and its black ink
                  "lv_obj_set_style_radius(clip, s_bubble_r, 0);", "lv_obj_set_style_text_font(w, &s_chat_font, 0);",
                  "lv_obj_set_style_max_width(clip, CHAT_BUBBLE_MAX, 0);", "lv_obj_set_x(c, CHAT_COL_X);",
                  "lv_obj_add_flag(s_camcards[k].badge, LV_OBJ_FLAG_HIDDEN);",
                  # drawing again: the dark media bubble back
                  "lv_obj_set_size(c, CAMCARD_W, CAMCARD_H);", "lv_obj_set_size(clip, CAMCARD_W, CAMCARD_H);",
                  "lv_obj_set_style_bg_color(clip, lv_color_hex(CAMCARD_DARK), 0);"):
            self.assertIn(s, f)
        self.assertIn("lv_label_set_long_mode(words, LV_LABEL_LONG_WRAP);", self.CARD)
        self.assertIn("lv_obj_add_event_cb(clip, camcard_tap_cb, LV_EVENT_CLICKED, NULL);", self.CARD)

    def test_tap_opens(self):
        self.assertIn("lv_obj_add_event_cb(clip, camcard_tap_cb, LV_EVENT_CLICKED, NULL);", self.CARD)
        tap = body(self.N, "static void camcard_tap_cb(lv_event_t *e)")
        self.assertIn("draw_card_tap(s_camcards[k].id)", tap)
        self.assertIn("watch_open_camera(s_camcards[k].id, s_camcards[k].title, s_camcards[k].sub);", tap)
        self.assertNotIn("CLICKABLE", self.CARD[self.CARD.index("lv_obj_t *badge = box("):])   # the badge passes taps to the bubble


class Reveal(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.L = lib("draw_logic.c")
        cls.L.draw_reveal_due.restype = ctypes.c_bool

    def due(self, was, now, flag):
        return self.L.draw_reveal_due(was, now, ctypes.byref(flag))

    def test_once(self):
        NONE, LOADING, PICTURE, FAILED = 0, 1, 2, 3
        f = ctypes.c_bool(False)
        self.assertFalse(self.due(NONE, LOADING, f))
        self.assertTrue(self.due(LOADING, PICTURE, f))    # the new picture: full screen
        self.assertTrue(f.value)
        self.assertFalse(self.due(PICTURE, PICTURE, f))   # again (a state shown twice): never
        self.assertFalse(self.due(LOADING, PICTURE, f))   # tried again after all: once is once
        g = ctypes.c_bool(False)
        self.assertFalse(self.due(FAILED, PICTURE, g))    # not from a failure straight to a picture
        self.assertTrue(g.value)                          # ...and that picture used its chance

    def test_hooks(self):
        n = read("nav.c")
        st = body(n, "void nav_chat_drawing_state(const char *id, int state, const char *words)")
        self.assertIn("bool reveal = draw_reveal_due((dcard_t)s_camcards[k].dstate, (dcard_t)state, &s_camcards[k].revealed);", st)
        self.assertLess(st.index("draw_reveal_due("), st.index("s_camcards[k].dstate = state;"))
        # once its bubble is in the chat with its picture (22 Dec 10:26 AM): the reveal would take the waiting picture
        self.assertIn("if (reveal) { s_camcards[k].reveal_wait = true; if (s_camcards[k].shown && camcard_px(k)) camcard_reveal(k); }", st)
        self.assertIn("if (s_camcards[k].reveal_wait && camcard_px(k)) camcard_reveal(k);", body(n, "static void camcard_show(int k, bool land)"))
        self.assertIn("if (reveal_ok()) draw_card_reveal(id);", body(n, "static void camcard_reveal(int k)\n{"))
        self.assertIn("static bool reveal_ok(void) { return !cam_alert_showing(); }", n)   # in a call too (22 Dec 11:26 AM)
        # scroll-back and SD decodes bind pixels, never a state: no reveal there; videos never call it
        for f in ("bool nav_chat_drawing_bind(", "void nav_chat_camera_set("):
            self.assertNotIn("draw_card_reveal", body(n, f))
        # the look only reveals the one put off (a player up, or no room in a call: s_reveal_later, cleared once used)
        self.assertEqual(body(n, "bool nav_chat_drawing_look(").count("draw_card_reveal"), 1)
        self.assertIn("draw_card_reveal(s_reveal_later);", body(n, "bool nav_chat_drawing_look("))
        self.assertIn("s_camcards[k].revealed = s_camcards[k].had_px = false;", body(n, "static bool card_make("))
        d = read("draw.c")
        r = body(d, "void draw_card_reveal(const char *id)")
        self.assertIn("atomic_store(&s_reveal, seq);", r)
        self.assertIn("atomic_store(&s_job_open, seq);", r)   # the same open job as a tap
        o = body(d, "static void open_one(uint32_t seq)")
        self.assertIn("bool reveal = atomic_exchange(&s_reveal, 0) == seq;", o)
        self.assertIn("cam_alert_reveal(id, subject, px, side);", body(d, "static int full_show(uint32_t seq, bool reveal)"))
        self.assertNotIn("DRAW_REVEAL_MS", read("draw_logic.h"))   # no timeout: it stays till a tap or a swipe
        self.assertIn("static inline void draw_card_reveal(const char *id) { (void)id; }", read("draw.h"))

    def test_stays_till_closed(self):   # owner, 22 Dec 11:26 AM: up till a tap or a swipe, no timeout
        c = read("cam_alert.c")
        sh = body(c, "static void show(const char *id, const char *where, const char *line, uint16_t *px, int side, bool over_app, bool opened, bool still)")
        self.assertIn("s_reveal = still && !strcmp(s_reveal_id, s_id) && now - s_reveal_at < 10000;", sh)
        self.assertIn("s_reveal_id[0] = 0;", sh)   # taken: a later tap is no reveal
        self.assertLess(sh.index("s_reveal = false;"), sh.index("free_all();"))   # one replaced isn't "closed"
        for gone in ("s_reveal_now", "s_reveal_ms", "int ms)"):
            self.assertNotIn(gone, c)
        self.assertIn("void cam_alert_reveal(const char *id, const char *title, uint16_t *px, int side);", read("cam_alert.h"))


class FrostedWeatherCard(unittest.TestCase):   # owner, 22 Dec 9:03 AM: option B, the sky shows through, no blur
    W = read("weather_card.c")
    WH = read("weather_card.h")

    def test_the_voice_strips_glass(self):
        v = read("voicechat.c")
        self.assertIn("&ui_frost_clear", v)   # the strip is clear glass since 27 Dec; the card keeps the old smoky tint
        self.assertIn("#define WEATHER_CARD_TINT   0x1C1C1E", self.WH)
        self.assertIn("#define WEATHER_CARD_TINT_A 165", self.WH)   # the strip's 150, raised for contrast over sun
        c = body(self.W, "lv_obj_t *weather_card_create(lv_obj_t *parent, const char *json, int radius)")
        self.assertIn("lv_obj_set_style_bg_opa(card, WEATHER_CARD_TINT_A, 0);", c)
        self.assertNotIn("LV_OPA_COVER", c)
        self.assertIn("lv_obj_set_style_border_width(card, 1, 0);", c)
        self.assertIn("lv_obj_set_style_border_opa(card, OPA_RIM, 0);", c)
        self.assertEqual(int(define(self.W, "OPA_RIM")), 77)    # 30%
        self.assertEqual(int(define(self.W, "OPA_DIM")), 200)   # 78%
        for no in ("blur(", "C_PANEL", "C_CARD", "bg_opa(p, LV_OPA_COVER"):
            self.assertNotIn(no, self.W)

    def test_layout(self):   # city and condition, icon + big temperature + H/L stacked, a thin line, three days
        w = self.W
        self.assertIn("lv_obj_set_size(rule, CARD_IN, 1);", w)
        self.assertIn("lv_obj_set_style_bg_opa(rule, OPA_RULE, 0);", w)
        self.assertIn("icon(mid, str(w, \"kind\"), true);", w)
        self.assertIn("text(mid, &inter_regular_80_num, false, t);", w)
        self.assertIn("if (dim) lv_obj_set_style_text_opa(l, OPA_DIM, 0);", w)
        self.assertIn("lv_obj_set_style_text_color(l, lv_color_hex(C_INK), 0);", w)   # all ink is white

    def test_contrast_over_the_brightest_sky(self):   # sun.jpg under the card, mixed with the tint (worked out 22 Dec)
        self.assertIn("6.4:1", self.W)
        self.assertIn("4.7:1", self.W)


class WeatherTurnIsSpokenNotTyped(unittest.TestCase):   # 9:03 AM: "It's just narrating the bubble itself"
    N = read("nav.c")

    def test_the_card_marks_the_turn(self):
        f = body(self.N, "void nav_chat_weather(const char *json)")
        self.assertIn("if (s_turn != TURN_NONE && !music_card_json(json)) s_said_by_card = true;", f)
        self.assertLess(f.index("row_delete(s_live);"), f.index("s_said_by_card = true"))   # the dots or words before it go

    def test_no_puffs_bubble_in_an_ask(self):   # the Claude / push-to-talk path
        self.assertIn("if (s_said_by_card) { bsp_display_unlock(); return; }   // narrating the weather card: spoken, not typed",
                      body(self.N, "void nav_chat_say(const char *sentence, int ms)"))
        e = body(self.N, "void nav_chat_end(const char *you, const char *claude)")
        self.assertIn("if (s_live_len == 0 && have_answer && !s_said_by_card) {", e)   # never typed out at the end either
        self.assertIn("s_said_by_card = false;", e)
        self.assertIn("s_said_by_card = false;", body(self.N, "void nav_chat_listen(void)"))

    def test_no_puffs_bubble_in_a_call(self):   # the GPT live path: no bubble, so no word ticks (live_show makes them)
        s = body(self.N, "void nav_chat_live_say(const char *more)")
        self.assertLess(s.index("if (s_said_by_card) { bsp_display_unlock(); return; }"), s.index("start_reply();"))
        c = body(self.N, "void nav_chat_live_card(const char *json)")
        self.assertIn("if (s_live && s_live_len && music_card_json(json)) reply_dots_end();", c)   # "Let me look" goes too, for weather
        self.assertIn("s_said_by_card = false;   // a new turn", body(self.N, "static void live_row(void)"))
        self.assertIn("s_said_by_card = false;", body(self.N, "void nav_chat_live_break(void)"))
        self.assertIn("s_said_by_card = false;", body(self.N, "void nav_chat_live_done(void)"))
        self.assertIn("ui_micro_text_shown(buf, &s_live_sents, true);", self.N)   # the ticks only come with shown words


class WeatherAskHoldsTheWords(unittest.TestCase):   # 22 Dec: no flash of Puffs' words before a weather card
    N = read("nav.c")

    def test_words_list(self):
        L = lib("weather_turn_logic.c", "draw_logic.c")
        L.weather_turn_ask.restype = ctypes.c_bool
        L.weather_turn_ask.argtypes = [ctypes.c_char_p]
        for yes in ("What's the weather like?", "Is it going to RAIN today", "temperature outside", "any snow tomorrow",
                    "Forecast for Chicago", "will it be raining", "do I need an umbrella"):
            self.assertTrue(L.weather_turn_ask(yes.encode()), yes)
        for no in ("Tell me a joke", "play some music", "brain teaser", "train times", "", "draw a chainsaw guy"):
            self.assertFalse(L.weather_turn_ask(no.encode()), no)
        self.assertFalse(L.weather_turn_ask(None))
        self.assertEqual(read("weather_turn_logic.c").count("WEATHER_ASK_WORDS[]"), 1)   # one list

    def test_held_300_ms_in_both_paths(self):
        n = self.N
        self.assertIn("#define CHAT_WEATHER_HOLD_MS 300", n)
        self.assertIn("s_weather_ask = weather_turn_ask(text);", body(n, "static void you_set(const char *text)"))
        self.assertIn("s_reply_ms = esp_timer_get_time() / 1000;", body(n, "static void start_reply(void)"))
        self.assertIn("if (reply_held()) return;", body(n, "static void live_tick(void)"))   # the typing (calls and asks)
        self.assertIn("if (NAV_SPEAKER && !reply_held()) live_flush();", body(n, "void nav_chat_say(const char *sentence, int ms)"))
        # a card within the hold: the held words go with s_live and never show; the next turn starts clear
        self.assertIn("row_delete(s_live);", body(n, "void nav_chat_weather(const char *json)"))
        for f in ("static void live_row(void)", "void nav_chat_listen(void)", "void nav_chat_live_break(void)",
                  "void nav_chat_end(const char *you, const char *claude)"):
            self.assertIn("s_weather_ask = false;", body(n, f), f)


if __name__ == "__main__":
    unittest.main()


class RevealLater(unittest.TestCase):   # only with a player already up, or no room for it in a call (then after the call)
    def test_deferred_once(self):
        src = (pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main" / "nav.c").read_text()
        self.assertIn('snprintf(s_reveal_later, sizeof(s_reveal_later), "%s", id);', src)
        self.assertIn("bool later_ok = reveal_ok() && (!s_reveal_later_noroom || (!live_busy() && !talk_busy()));", src)
        self.assertIn("if (s_reveal_later[0] && later_ok) {", src)
        self.assertIn("#define REVEAL_LATER_US (10LL * 60 * 1000000)", src)
        look = src[src.index("bool nav_chat_drawing_look("):]
        self.assertLess(look.index("draw_card_reveal(s_reveal_later);"), look.index("        s_reveal_later[0] = 0;\n    }"))


class NoRoomIsCalm(unittest.TestCase):   # 22 Dec 10:22 AM: "no room for its card picture" 45 times in 22 s, the card stuck
    D = read("draw.c")
    N = read("nav.c")

    def test_backs_off_and_logs_once(self):
        nr = body(self.D, "static void noroom(uint32_t seq, int r, bool never)")
        self.assertIn("#define NOROOM_FIRST_MS  1000", self.D)
        self.assertIn("#define NOROOM_MAX_MS    8000", self.D)
        self.assertIn("#define NOROOM_GIVEUP_MS 20000", self.D)
        self.assertIn("else s_nr.wait = s_nr.wait * 2 > NOROOM_MAX_MS ? NOROOM_MAX_MS : s_nr.wait * 2;", nr)   # 1, 2, 4, 8 s
        self.assertIn("s_nr.next = now + s_nr.wait;", nr)
        self.assertIn("bool log = !s_nr.logged;", nr)   # once per drawing, with the largest block free
        self.assertIn("heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM)", nr)
        self.assertEqual(self.D.count("no room for its card picture"), 1)
        t = body(self.D, "void draw_tick(void)")
        # the look never asks again for the one without room: only its calm tries do
        self.assertIn("if (w != nr) atomic_store(&s_job_show, w);", t)
        self.assertIn("if (due && !atomic_load(&s_task_on) && !atomic_load(&s_job_show)) atomic_store(&s_job_show, nr);", t)
        # at once when a call ends or Messages opens
        self.assertIn("if (s_nr.seq && ((was_call && !call) || (!was_open && open))) s_nr.next = 0;", t)

    def test_frees_what_can_be_rebuilt_first(self):
        a = body(self.D, "static bool card_pic_alloc(media_pic_t *m, int r)")
        self.assertLess(a.index("watch_warm_free();"), a.rindex("media_pic_alloc("))
        self.assertLess(a.index("nav_chat_media_drop_all();"), a.rindex("media_pic_alloc("))

    def test_tap_to_show_after_20_s(self):
        nr = body(self.D, "static void noroom(uint32_t seq, int r, bool never)")
        self.assertIn("if (never || now - s_nr.since >= NOROOM_GIVEUP_MS) { s_nr.gave_up = true; s_nr.next = INT64_MAX; }", nr)
        self.assertIn("nav_chat_drawing_noroom(id);", body(self.D, "void draw_tick(void)"))
        f = body(self.N, "void nav_chat_drawing_noroom(const char *id)")
        self.assertIn('camcard_fail_look(k, true, "Tap to show the drawing");', f)   # the white failure-style bubble
        self.assertIn("camcard_show(k, true);", f)   # at the bottom
        tap = body(self.D, "void draw_card_tap(const char *id)")
        self.assertIn("bool show = s_nr.seq == seq && s_nr.gave_up;", tap)   # a tap tries its picture again, not a new drawing
        self.assertLess(tap.index("if (show) { atomic_store(&s_job_show, seq); return; }"), tap.index("event(seq, DE_TAP, DRAW_OK);"))
        self.assertIn("if (s_camcards[k].noroom) { s_camcards[k].noroom = false; camcard_fail_look(k, false, NULL); }", body(self.N, "static void camcard_take(int k, media_pic_t *m)"))

    def test_pill_never_sticks(self):
        t = body(self.D, "void draw_tick(void)")
        self.assertIn("#define PENDING_MAX_MS 30000", self.D)
        self.assertIn("if (!gone && now_ms() - s_pending_ms > PENDING_MAX_MS && !(s_nr.seq == pend && s_nr.gave_up))", t)
        self.assertIn("if (gone) { unsigned e = pend; atomic_compare_exchange_strong(&s_pending, &e, 0); }", t)


class DrawingOnlyOnceDone(unittest.TestCase):   # owner, 22 Dec 10:26 AM: "don't even show the draw message until the image has returned"
    D = read("draw.c")
    N = read("nav.c")

    def test_no_card_while_pending(self):
        t = body(self.D, "void draw_tick(void)")
        self.assertIn("if (d.st == DC_NONE || d.drop) continue;", t)   # the waiting bubble from the start
        self.assertIn("if (d.st == DC_PICTURE && !card_ready(d.seq)) continue;", t)   # drawn but not decoded: no card yet
        self.assertLess(t.index("!card_ready(d.seq)"), t.index("nav_chat_drawing(id, d.subject, when)"))
        r = body(self.D, "static bool card_ready(uint32_t seq)")
        self.assertIn("if (atomic_load(&s_bind) == seq || atomic_load(&s_full) == seq) return true;", r)
        self.assertIn("bool gave = s_nr.seq == seq && s_nr.gave_up;", r)
        # in the chat from the start: the waiting bubble (its ring), no tail till its picture
        c = body(self.N, "static bool card_make(")
        self.assertIn("if (drawing) { lv_obj_add_flag(ptail, LV_OBJ_FLAG_HIDDEN); s_wait_clip = clip; }", c)
        self.assertIn("s_camcards[k].shown = true;   // a drawing's bubble too: in the chat from the start", c)
        self.assertIn("if (!s_camcards[k].shown) continue;", body(self.N, "bool nav_chat_drawing_look(char *want, size_t n)"))
        # drawn again from a failure: waiting at the bottom, its ring from the start
        st = body(self.N, "void nav_chat_drawing_state(const char *id, int state, const char *words)")
        self.assertIn("if (s_camcards[k].wait) draw_wait_progress(s_camcards[k].wait, 0);", st)
        # no picture memory held until the drawing exists: taken in show_card_picture only, after DE_PICTURE
        one = body(self.D, "static void draw_one(uint32_t seq)")
        self.assertLess(one.index("reveal_now(seq);"), one.index("shown(seq, s_first_r);"))
        self.assertNotIn("show_card_picture", one)
        self.assertIn("show_card_picture(seq);", body(self.D, "static void shown(uint32_t seq, int r)   //"))   # DE_PICTURE is in reveal_now
        self.assertEqual(self.D.count("card_pic_alloc(&m, r)"), 1)

    def test_lands_last_once_whole(self):
        take = body(self.N, "static void camcard_take(int k, media_pic_t *m)")
        self.assertIn("if (s_camcards[k].drawing) {", take)
        self.assertIn("camcard_show(k, true);   // a drawing lands once its picture is whole", take)
        show = body(self.N, "static void camcard_show(int k, bool land)")
        self.assertIn("lv_obj_remove_flag(row, LV_OBJ_FLAG_HIDDEN);", show)
        self.assertIn("if (land && !was) { camcard_to_bottom(k); scroll_newest(); }", show)
        self.assertIn("lv_obj_move_to_index(row, -1);", body(self.N, "static void camcard_to_bottom(int k)"))
        # the pill stays on till then (draw_busy counts it), and goes once it's bound
        t = body(self.D, "void draw_tick(void)")
        self.assertIn("if (had) atomic_compare_exchange_strong(&s_pending, &e, 0);", t)

    def test_failure_lands_last(self):
        st = body(self.N, "void nav_chat_drawing_state(const char *id, int state, const char *words)")
        self.assertIn("if (failed) camcard_show(k, true);", st)


class TypingDotsOnePath(unittest.TestCase):   # 22 Dec 10:22 AM: "this thinking icon is stuck"
    N = read("nav.c")

    def test_one_path(self):
        e = body(self.N, "static void reply_dots_end(void)")
        self.assertIn("if (s_live && !s_live_shown) row_delete(s_live);", e)   # an empty bubble goes, dots and all
        self.assertIn("s_live = s_live_dots = NULL;", e)
        # every place a turn ends lets go through it, never by dropping the pointers alone
        self.assertNotIn("s_you = s_you_dots = s_live = s_live_dots = NULL;", self.N)
        # the old ways out that left an empty bubble with its dots behind
        self.assertNotIn("    s_live = NULL;\n    s_live_dots = NULL;\n    s_turn = TURN_LISTENING;", self.N)
        self.assertNotIn("if (s_turn != TURN_NONE) s_live = s_live_dots = NULL;", self.N)
        for f in ("void nav_chat_live_draft(const char *text)", "void nav_chat_live_done(void)", "void nav_chat_live_break(void)"):
            self.assertIn("reply_dots_end();", body(self.N, f), f)
        for f in ("static void live_row(void)", "void nav_chat_listen(void)", "static void drawing_turn_end(void)"):
            self.assertIn("reply_dots_end();", body(self.N, f), f)

    def test_call_end_leaves_no_dots(self):
        f = [b for b in re.findall(r"void nav_chat_live_call\(bool on\)\n\{.*?\n\}\n", self.N, re.S)]
        self.assertEqual(len(f), 1)
        self.assertIn("if (!on) { reply_dots_end(); s_turn = TURN_NONE; }", f[0])

    def test_timeout(self):
        t = body(self.N, "static void live_tick(void)")
        self.assertIn("#define REPLY_DOTS_MAX_MS 90000", self.N)
        self.assertLess(t.index("reply_dots_end();"), t.index("if (!s_live || s_live_shown >= s_live_len) return;"))

    def test_draw_ask_with_weather_still_shows_words(self):
        # only a weather card arriving makes a turn spoken-only; asking to draw the weather still shows Puffs' words
        self.assertIn("s_said_by_card = false;   // a new turn", self.N)
        self.assertNotIn("s_said_by_card = true", body(self.N, "void nav_chat_listen(void)"))
        self.assertNotIn("s_said_by_card = true", body(self.N, "static bool card_make("))
        # set in two places: as a weather card goes in, and as a call's list (show_text) stands in for its words
        self.assertEqual(self.N.count("s_said_by_card = true"), 2)
        self.assertIn("s_said_by_card = true;", body(self.N, "void nav_chat_live_text(const char *md)"))
        self.assertIn("if (s_turn != TURN_NONE && !music_card_json(json)) s_said_by_card = true;", self.N)
        # a held reply (the ask had "weather" in it) still shows its words once the hold is over, card or not
        self.assertIn("CHAT_WEATHER_HOLD_MS", self.N)
