"""Faces moves without LVGL's image transform (27 Dec, device: glide 17-24 fps at 136-143 us/row, slide up 24-29 fps
at 89-98 us/row). With only the 150 and 270 px sizes kept, a slot between them and a face on its 80 px small picture
were transformed every frame; while the sheet moves they are now drawn by pal_fast_blit (nearest-pixel rows into the
strip, no new memory), and LVGL's own draw comes back at rest (pal_fast_settle). The pictures' row is a 300 px band, so
a glide's one reorder no longer invalidates all 466 rows."""
import ctypes, pathlib, re, subprocess, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
NAV = (FW / "nav.c").read_text()

DRIVER = r'''
#include "pal_fast_logic.h"
#include "pals_logic.h"
int wanted(int m, int rgb, int opa, int scale, int rot) { return pal_fast_wanted(m, rgb, opa, scale, rot); }
void rect(int x1, int y1, int w, int h, int px, int py, int s, int *o)
{
    pal_rect_t r = pal_fast_rect(x1, y1, w, h, px, py, s);
    o[0] = r.x1; o[1] = r.y1; o[2] = r.x2; o[3] = r.y2;
}
int blit(unsigned short *dst, int ds, int bx, int by, int cx1, int cy1, int cx2, int cy2,
         const unsigned short *src, int sw, int sh, int ss, int rx1, int ry1, int rx2, int ry2)
{
    pal_rect_t c = { cx1, cy1, cx2, cy2 }, r = { rx1, ry1, rx2, ry2 };
    return pal_fast_blit(dst, ds, bx, by, c, src, sw, sh, ss, r);
}
int pal_y(void) { return PAL_Y; }
int pal_big(void) { return PAL_BIG; }
'''

U16 = ctypes.c_uint16


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i)]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "t.c").write_text(DRIVER)
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Werror", f"-I{FW}", "-o", str(d / "t.so"),
                        str(d / "t.c")], check=True)
        cls.L = ctypes.CDLL(str(d / "t.so"))

    def test_only_scaled_opaque_pictures_while_moving(self):
        w = self.L.wanted
        self.assertTrue(w(1, 1, 255, 300, 0))
        self.assertFalse(w(0, 1, 255, 300, 0))    # at rest: LVGL's own draw, the look unchanged
        self.assertFalse(w(1, 1, 255, 256, 0))    # 1:1 is already a plain copy
        self.assertFalse(w(1, 1, 215, 300, 0))    # the squeeze's dimming: LVGL
        self.assertFalse(w(1, 0, 255, 300, 0))    # not RGB565
        self.assertFalse(w(1, 1, 255, 300, 900))  # turned

    def rect(self, *a):
        o = (ctypes.c_int * 4)()
        self.L.rect(*a, o)
        return list(o)

    def test_rect_about_the_pivot(self):
        self.assertEqual(self.rect(10, 20, 150, 150, 75, 75, 256), [10, 20, 159, 169])
        # 150 shown at 190 (step 1 from step 0): grows about its centre as LVGL's transform does
        x1, y1, x2, y2 = self.rect(158, 173, 150, 150, 75, 75, 150 * 0 + 324)
        self.assertEqual(x2 - x1 + 1, round(150 * 324 / 256))
        self.assertAlmostEqual((x1 + x2) / 2, 158 + 74.5, delta=1)
        self.assertAlmostEqual((y1 + y2) / 2, 173 + 74.5, delta=1)

    def run_blit(self, src, sw, sh, r, clip, dw=20, dh=20, bx=0, by=0):
        S = (U16 * len(src))(*src)
        D = (U16 * (dw * dh))(*([0xFFFF] * (dw * dh)))
        n = self.L.blit(D, dw, bx, by, *clip, S, sw, sh, sw, *r)
        return n, [list(D[y * dw:(y + 1) * dw]) for y in range(dh)]

    def test_one_to_one_is_an_exact_copy(self):
        src = list(range(1, 17))   # 4 x 4
        n, d = self.run_blit(src, 4, 4, (2, 3, 5, 6), (0, 0, 19, 19))
        self.assertEqual(n, 4)
        for y in range(4):
            self.assertEqual(d[3 + y][2:6], src[y * 4:(y + 1) * 4])
        self.assertEqual(d[2][2], 0xFFFF)   # nothing outside the picture
        self.assertEqual(d[3][6], 0xFFFF)

    def test_doubled_and_halved(self):
        src = [1, 2, 3, 4]   # 2 x 2
        n, d = self.run_blit(src, 2, 2, (0, 0, 3, 3), (0, 0, 19, 19))
        self.assertEqual([r[:4] for r in d[:4]], [[1, 1, 2, 2], [1, 1, 2, 2], [3, 3, 4, 4], [3, 3, 4, 4]])
        src = list(range(16))   # 4 x 4 at 2 x 2: every other pixel, never past the edge
        n, d = self.run_blit(src, 4, 4, (0, 0, 1, 1), (0, 0, 19, 19))
        self.assertEqual([r[:2] for r in d[:2]], [[5, 7], [13, 15]])

    def test_clip_and_strip_offset(self):
        src = list(range(1, 17))
        # a strip whose first row is screen row 10, clipped to rows 11..12 and columns 3..4
        n, d = self.run_blit(src, 4, 4, (2, 10, 5, 13), (3, 11, 4, 12), dw=8, dh=4, bx=0, by=10)
        self.assertEqual(n, 2)
        self.assertEqual(d[0], [0xFFFF] * 8)
        self.assertEqual(d[1][2:6], [0xFFFF, 6, 7, 0xFFFF])
        self.assertEqual(d[2][2:6], [0xFFFF, 10, 11, 0xFFFF])
        self.assertEqual(self.run_blit(src, 4, 4, (2, 10, 5, 13), (6, 0, 9, 9))[0], 0)   # outside: nothing

    def test_the_row_band_holds_the_bounce(self):
        h = int(re.search(r"#define PAL_ROW_H (\d+)", NAV).group(1))
        top = self.L.pal_y() - h // 2
        bounce = self.L.pal_big() * 271 // 256
        self.assertLessEqual(top, self.L.pal_y() - bounce // 2 - 2)
        self.assertGreaterEqual(top + h, self.L.pal_y() + bounce // 2 + 2)
        self.assertLess(h, 466)


class Presence(unittest.TestCase):
    def test_registered_before_the_images_own_draw(self):
        self.assertIn("lv_obj_add_event_cb(s_pal_img[k], pal_fast_draw_cb, (lv_event_code_t)(LV_EVENT_DRAW_MAIN | "
                      "LV_EVENT_PREPROCESS), (void *)(intptr_t)k);", NAV)
        b = body(NAV, "static void pal_fast_draw_cb(lv_event_t *e)")
        self.assertIn("pal_fast_wanted(pal_fast_moving()", b)
        self.assertIn("ui_layer_drain(layer, \"pals move\")", b)   # what's under it drawn first
        self.assertLess(b.index("pal_fast_blit("), b.index("lv_event_stop_processing(e);"))
        self.assertNotIn("malloc", b)   # no new memory

    def test_every_move_counts(self):
        b = body(NAV, "static bool pal_fast_moving(void)")
        for m in ("s_pal_dragging", "s_pal_picking", "gp_spring_running(s_pals)",
                  "lv_obj_get_style_translate_y(s_pals, 0) != 0", "lv_anim_get(s_pal_row, pal_slide_exec)"):
            self.assertIn(m, b)
        sw = body(NAV, "static void pals_swipe_cb(lv_event_t *e)")
        self.assertIn("if (dx) s_pal_dragging = true;", sw)
        self.assertIn("s_pal_dragging = false;", sw)
        self.assertIn("s_pal_dragging = false;", body(NAV, "static void pals_closed(void)\n{"))

    def test_rest_drawn_by_lvgl_again(self):
        b = body(NAV, "static void pal_fast_settle(lv_timer_t *t)")
        self.assertTrue(b.split("{", 1)[1].lstrip().startswith("if (pal_fast_moving()) return;"))
        self.assertIn("lv_obj_invalidate(s_pal_img[k]);", b)
        self.assertIn("lv_timer_pause(t);", b)
        self.assertIn("s_pal_fast_t = lv_timer_create(pal_fast_settle, 30, NULL);", NAV)

    def test_no_zoom_during_the_glide(self):
        lay = body(NAV, "static void pal_layout(int32_t dx)")
        self.assertNotIn("lv_image_set_scale", lay)
        self.assertNotIn("set_style_opa", lay)
        self.assertNotIn("image_opa", lay)

    def test_row_band_and_its_children(self):
        self.assertIn("s_pal_row = box(s_pals, 466, PAL_ROW_H, 0, 0);", NAV)
        self.assertIn("lv_obj_set_pos(s_pal_row, 0, PAL_ROW_Y);", NAV)
        for o in ("s_pal_none[k], 233, PAL_Y", "s_pal_img[k], 233, PAL_Y", "s_pal_live, 233, PAL_Y",
                  "s_pal_check, 233 + PAL_BIG / 2 - 40, PAL_Y - PAL_BIG / 2 + 40"):
            self.assertIn(f"at_row({o});", NAV)
            self.assertNotIn(f" at({o});", NAV)

    def test_the_kept_block_still_has_one_freer(self):
        self.assertEqual(len(re.findall(r"heap_caps_free\(s_pal_res\)", NAV)), 1)


if __name__ == "__main__":
    unittest.main()
