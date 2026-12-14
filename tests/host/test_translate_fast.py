"""perf/30fps (13 Dec): a translate change no longer costs a layout pass over every screen
(firmware/main/translate_fast.c). The real translate() is compiled against a small stand-in
for LVGL and must take the fast path only in the plain case, and leave every other case
(already dirty, flex-placed, content-sized parent, a widget, a pending scroll readjust)
to LVGL's normal pass with its dirty marks intact."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"

STUB = r"""
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
typedef uint32_t lv_style_selector_t;
typedef struct { int dummy; } lv_obj_class_t;
static const lv_obj_class_t lv_obj_class, lv_image_class;
typedef struct lv_obj_t {
    struct lv_obj_t *parent, *scr; const lv_obj_class_t *cls;
    unsigned layout_inv : 1, readjust_scroll_after_layout : 1, scr_layout_inv : 1;
    int w_style, h_style, flexed, tr, moved_to, handler_dirties_scroll;
} lv_obj_t;
#define LV_SIZE_CONTENT 2001
#define LV_PART_MAIN 0
static lv_obj_t *lv_obj_get_parent(lv_obj_t *o) { return o->parent; }
static lv_obj_t *lv_obj_get_screen(lv_obj_t *o) { return o->scr; }
static const lv_obj_class_t *lv_obj_get_class(lv_obj_t *o) { return o->cls; }
static bool lv_obj_is_layout_positioned(lv_obj_t *o) { return o->flexed; }
static int lv_obj_get_style_width(lv_obj_t *o, int p) { (void)p; return o->w_style; }
static int lv_obj_get_style_height(lv_obj_t *o, int p) { (void)p; return o->h_style; }
static void lv_obj_refr_pos(lv_obj_t *o) { o->moved_to = o->tr; }
static void real(lv_obj_t *o, int32_t v)   // LVGL's setter: the value, then the three dirty marks
{
    o->tr = v; o->layout_inv = 1;
    if (o->parent) o->parent->layout_inv = 1;
    if (o->scr) o->scr->scr_layout_inv = 1;
    if (o->handler_dirties_scroll) o->readjust_scroll_after_layout = 1;
}
static void __real_lv_obj_set_style_translate_x(lv_obj_t *o, int32_t v, lv_style_selector_t s) { (void)s; real(o, v); }
static void __real_lv_obj_set_style_translate_y(lv_obj_t *o, int32_t v, lv_style_selector_t s) { (void)s; real(o, v); }
%s
static lv_obj_t scr, par, o;
static void fresh(void)
{
    scr = (lv_obj_t){ .cls = &lv_obj_class };
    par = (lv_obj_t){ .parent = &scr, .scr = &scr, .cls = &lv_obj_class, .w_style = 466, .h_style = 466 };
    o = (lv_obj_t){ .parent = &par, .scr = &scr, .cls = &lv_obj_class, .w_style = 466, .h_style = 466, .moved_to = -1 };
}
static int fast(void) { return o.moved_to == o.tr && !o.layout_inv && !par.layout_inv && !scr.scr_layout_inv; }
static int slow(void) { return o.moved_to == -1 && o.layout_inv && par.layout_inv && scr.scr_layout_inv; }
int main(void)
{
    fresh(); __wrap_lv_obj_set_style_translate_y(&o, 40, 0); if (!fast()) return 1;
    fresh(); __wrap_lv_obj_set_style_translate_x(&o, -7, 0); if (!fast()) return 2;
    fresh(); scr.scr_layout_inv = 1; __wrap_lv_obj_set_style_translate_y(&o, 40, 0); if (!slow()) return 3;
    fresh(); par.layout_inv = 1; __wrap_lv_obj_set_style_translate_y(&o, 40, 0); if (!slow()) return 4;
    fresh(); o.layout_inv = 1; __wrap_lv_obj_set_style_translate_y(&o, 40, 0); if (!slow()) return 5;
    fresh(); o.flexed = 1; __wrap_lv_obj_set_style_translate_y(&o, 40, 0); if (!slow()) return 6;
    fresh(); par.h_style = LV_SIZE_CONTENT; __wrap_lv_obj_set_style_translate_y(&o, 40, 0); if (!slow()) return 7;
    fresh(); par.w_style = LV_SIZE_CONTENT; __wrap_lv_obj_set_style_translate_x(&o, 40, 0); if (!slow()) return 8;
    fresh(); o.cls = &lv_image_class; __wrap_lv_obj_set_style_translate_x(&o, 40, 0); if (!slow()) return 9;
    fresh(); __wrap_lv_obj_set_style_translate_y(&o, 40, 0x10000); if (!slow()) return 10;      // a state/part selector
    fresh(); o.handler_dirties_scroll = 1; __wrap_lv_obj_set_style_translate_y(&o, 40, 0); if (!slow()) return 11;
    fresh(); o.parent = 0; __wrap_lv_obj_set_style_translate_y(&o, 40, 0); if (o.moved_to != -1 || !o.layout_inv) return 12;
    printf("ok\n");
    return 0;
}
"""


class TranslateFast(unittest.TestCase):
    def test_fast_only_in_the_plain_case(self):
        src = (FW / "translate_fast.c").read_text()
        body = src[src.index("static uint32_t s_fast"):]
        with tempfile.TemporaryDirectory() as d:
            c = Path(d) / "t.c"
            c.write_text(STUB % body)
            exe = Path(d) / "t"
            subprocess.run(["cc", "-O1", "-Wall", "-Wno-unused-function", "-Wno-unused-const-variable", "-o", str(exe), str(c)], check=True)
            out = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual((out.returncode, out.stdout.strip()), (0, "ok"))

    def test_wrapped_at_link(self):
        cm = (FW / "CMakeLists.txt").read_text()
        self.assertIn("--wrap=lv_obj_set_style_translate_x", cm)
        self.assertIn("--wrap=lv_obj_set_style_translate_y", cm)
        self.assertIn('"translate_fast.c"', cm)


if __name__ == "__main__":
    unittest.main()
