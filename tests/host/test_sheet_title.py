"""A list's title is gone before it reaches the grab bar (31 Dec: in Cameras the bar cut through the letters), in every app that has one.
The firmware's own lines in real LVGL, with each app's layout; and Cameras' rows end above the page dots, where nothing else shows."""
import re
import unittest

import lvgl_host as H

D, ST, CAMS, PAGER, PG_H = ((H.FW / f).read_text() for f in ("ui_drag.c", "ui_status.h", "cameras_app.c", "ui_pager.c", "ui_pager.h"))
num = lambda s, n: int(re.search(rf"#define {n} +(\d+)", s)[1])   # noqa: E731

MAIN = '''
LV_FONT_DECLARE(inter_bold_28) LV_FONT_DECLARE(inter_semibold_26)
static uint8_t fb[466 * 466 * 2];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { lv_display_flush_ready(d); }
static lv_obj_t *box(lv_obj_t *p, int w, int h) { lv_obj_t *o = lv_obj_create(p); lv_obj_remove_style_all(o); lv_obj_set_size(o, w, h); lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE); return o; }
static lv_obj_t *words(lv_obj_t *p, const lv_font_t *f) { lv_obj_t *l = lv_label_create(p); lv_obj_set_style_text_font(l, f, 0); lv_obj_set_style_text_color(l, lv_color_white(), 0); lv_label_set_text(l, "HEHEH"); return l; }
static lv_obj_t *list(void)
{
    lv_obj_t *s = box(lv_screen_active(), 466, 466);
    lv_obj_add_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(s, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(s, UI_SHEET_TOP, 0);
    lv_obj_add_event_cb(s, title_cb, LV_EVENT_SCROLL, NULL);
    lv_obj_add_event_cb(s, title_cb, LV_EVENT_LAYOUT_CHANGED, NULL);
    return s;
}
// the first row of white in the letters, and how white it is: -1, nothing to see
static int top(int *lit)
{
    lv_obj_invalidate(lv_screen_active()); lv_refr_now(NULL);
    *lit = 0; int y0 = -1;
    for (int y = 0; y < 300; y++) for (int x = 180; x < 290; x++) { int v = (((uint16_t *)fb)[y * 466 + x] >> 5 & 63) * 4; if (v > 24 && y0 < 0) y0 = y; if (v > *lit) *lit = v; }
    return y0;
}
int main(void)
{
    lv_init();
    lv_display_t *d = lv_display_create(466, 466);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, fb, NULL, sizeof(fb), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(d, flush);
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
    for (int app = 0; app < 4; app++) {
        lv_obj_t *s = list(), *p = s, *h;
        if (app == 0) ui_sheet_title(words(s, &inter_semibold_26));          // Cameras
        else if (app == 1) ui_sheet_title(words(s, &inter_bold_28));         // Voice notes
        else {
            if (app == 3) { lv_obj_add_flag(box(s, 466, 50), LV_OBJ_FLAG_HIDDEN); p = box(s, 466, LV_SIZE_CONTENT); lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN); }   // Settings, Haptics: a page in the list
            h = box(p, 466, 64); ui_sheet_title(h);                          // Alerts: a row with the words in its middle
            if (app == 3) lv_obj_set_style_margin_top(h, 12, 0);
            lv_obj_center(words(h, &inter_bold_28));
        }
        box(s, 386, 1200);
        for (int y = 0; y <= 80; y++) { int lit, t; lv_obj_scroll_to_y(s, y, LV_ANIM_OFF); t = top(&lit); printf("%d %d %d %d\\n", app, y, t, lit); }
        lv_obj_scroll_to_y(s, 0, LV_ANIM_OFF); int lit, t = top(&lit); printf("%d -1 %d %d\\n", app, t, lit);   // back at the top: whole
        // a page put back with the list already at the top, its title still gone from before
        if (app == 3) { lv_obj_set_style_opa(h, 0, 0); lv_obj_t *park = box(lv_screen_active(), 1, 1); lv_obj_set_parent(p, park); lv_obj_update_layout(s); lv_obj_set_parent(p, s); lv_obj_move_to_index(p, 0); lv_obj_update_layout(s); t = top(&lit); printf("3 -2 %d %d\\n", t, lit); }
        lv_obj_delete(s);
    }
    return 0;
}
'''


@unittest.skipUnless(H.available(), "no LVGL here")
class Fades(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        src = '#include <stdio.h>\n#include "lvgl.h"\n' + "\n".join(f"#define {n} {num(s, n)}" for n, s in (
            ("UI_SHEET_GRAB_Y", (H.FW / "ui_drag.h").read_text()), ("UI_SHEET_GRAB_H", (H.FW / "ui_drag.h").read_text()), ("UI_SHEET_TOP", ST)))
        src += "\n" + D[D.index("#define SHEET_TITLE"):D.index("void ui_scroll_rubber(")] + MAIN
        cls.r = {}
        for line in H.run(src, *(H.FW / f"inter_{f}.c" for f in ("bold_28", "semibold_26"))).split("\n"):
            if line:
                a, y, t, lit = map(int, line.split())
                cls.r[a, y] = (t, lit)

    def test_whole_at_rest_and_back_again(self):
        for a in range(4):
            self.assertGreater(self.r[a, 0][1], 245, a)
            self.assertEqual(self.r[a, 0], self.r[a, -1], a)

    def test_gone_before_the_bar(self):
        bar = num((H.FW / "ui_drag.h").read_text(), "UI_SHEET_GRAB_Y") + num((H.FW / "ui_drag.h").read_text(), "UI_SHEET_GRAB_H")
        for (a, y), (t, lit) in self.r.items():
            self.assertTrue(t == -1 or t >= bar, (a, y, t, lit))
        for a in range(4):
            self.assertEqual(self.r[a, 80], (-1, self.r[a, 80][1]), a)

    def test_goes_evenly(self):
        for a in range(4):
            v = [self.r[a, y][1] for y in range(81)]
            self.assertLessEqual(max(p - q for p, q in zip(v, v[1:])), 40, a)
            self.assertEqual(v, sorted(v, reverse=True), a)

    def test_a_page_put_back_at_the_top_has_its_title(self):
        self.assertEqual(self.r[3, -2], self.r[3, 0])


class EveryApp(unittest.TestCase):
    def test_each_title_has_it(self):
        for f, head in (("cameras_app.c", "static void title("), ("nav.c", "static void m_title("), ("haptic_lab.c", "static void title("),
                        ("watch.c", "static void page_title("), ("vnotes_app.c", "static void list_build(")):
            self.assertIn("ui_sheet_title(", H.func((H.FW / f).read_text(), head), f)

    def test_each_list_asks(self):   # all of them scroll with the shared stretch
        b = H.func(D, "void ui_scroll_rubber(lv_obj_t *list)")
        self.assertIn("title_cb, LV_EVENT_SCROLL,", b)
        self.assertIn("title_cb, LV_EVENT_LAYOUT_CHANGED,", b)


class Dots(unittest.TestCase):
    def test_three_whole_rows_above_the_fade(self):
        top = num(ST, "UI_SHEET_TOP") + 33 + 14   # the title's line (inter_semibold_26 is 32 or 33 high) and its gap
        end = top + 3 * num(CAMS, "ROW_H") + 2 * num(CAMS, "ROW_GAP")
        text_end = end - (num(CAMS, "ROW_H") - 58) // 2
        self.assertLess(text_end, num(PG_H, "UI_DOTS_FADE"))
        self.assertLess(end, num(PG_H, "UI_DOTS_FOOT"))
        self.assertLess(num(PG_H, "UI_DOTS_FOOT"), num(PG_H, "UI_DOTS_Y"))

    def test_pages_end_there_and_their_finger_does_not(self):
        b = H.func(PAGER, "void ui_pager_create(")
        self.assertIn("lv_obj_set_size(o, UI_PAGER_W, UI_DOTS_FOOT);", b)
        self.assertIn("lv_obj_remove_flag(f, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);", b)
        out = H.run('''#include <stdio.h>
#include "lvgl.h"
#include "src/core/lv_obj_event_private.h"
''' + H.func(PAGER, "static void page_hit(") + '''
int main(void)
{
    lv_init();
    lv_display_create(466, 466);
    lv_obj_t *s = lv_obj_create(lv_screen_active()), *o[3];
    lv_obj_remove_style_all(s); lv_obj_set_size(s, 1398, 466); lv_obj_remove_flag(s, LV_OBJ_FLAG_CLICKABLE);
    for (int i = 0; i < 3; i++) {
        o[i] = lv_obj_create(s); lv_obj_remove_style_all(o[i]); lv_obj_set_size(o[i], 466, 424); lv_obj_set_pos(o[i], 466 * i, 0);
        lv_obj_set_ext_click_area(o[i], 42); lv_obj_add_flag(o[i], LV_OBJ_FLAG_ADV_HITTEST); lv_obj_add_event_cb(o[i], page_hit, LV_EVENT_HIT_TEST, NULL);
    }
    for (int p = 0; p < 3; p++) {
        int bad = 0;
        lv_obj_set_style_translate_x(s, -466 * p, 0); lv_obj_update_layout(s);
        for (int y = 0; y < 466; y += 5) for (int x = 0; x < 466; x += 5) { lv_point_t at = { x, y }; bad += lv_indev_search_obj(lv_screen_active(), &at) != o[p]; }
        printf("%d ", bad);
    }
    return 0;
}
''')
        self.assertEqual(out.split(), ["0", "0", "0"])

    def test_made_up_rows_ask_and_open_nothing(self):
        self.assertIn("if (s_q && (kind == 3 || !s_seed)) xQueueSend", H.func(CAMS, "static void post("))
        self.assertIn('if (!strncmp(what, "camseed ", 8)) return camapp_seed(', (H.FW / "nav.c").read_text())


if __name__ == "__main__":
    unittest.main()
