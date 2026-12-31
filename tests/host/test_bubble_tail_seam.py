"""A bubble and its tail are one shape (31 Dec): the weather card's 1 px rim and half-covered corner pixels lay over the
tail as a light arc. The real chat_card_create, bubble and weather card on real LVGL, both sides, solid and see-through,
over dark, light and mixed grounds, at several scroll positions, drawn in 40-row strips as on the glass."""
import ctypes
import re
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

import lvgl_host as H

NAV = (H.FW / "nav.c").read_text()
CJSON = Path.home() / "esp" / "esp-idf" / "components" / "json" / "cJSON"
PROG = r'''
#include "lvgl.h"
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cam_alert_logic.h"
#include "weather_card.h"
#define heap_caps_malloc(n, c) malloc(n)
LV_FONT_DECLARE(inter_regular_26)
static long long esp_timer_get_time(void) { return 0; }
static lv_obj_t *s_chat_list, *s_wait_clip; static int s_bubble_r; static int64_t s_last_msg_ms; static lv_font_t s_chat_font;
static lv_image_dsc_t s_tail_dsc[2];
static lv_obj_t *none(void) { return NULL; }
#define music_card_json(j) 0
#define event_is_json(j) 0
#define music_card_create(r, j) none()
#define event_card_create(r, j) none()
#define place_is_json(j) (*(j) == 'p')
#define place_card_create(row, j, r) plate(row, r)
@@CODE@@
static uint8_t strip[466 * 40 * 2]; static uint16_t glass[466 * 466];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { int w = lv_area_get_width(a); for (int y = a->y1; y <= a->y2; y++) memcpy(glass + y * 466 + a->x1, p + (y - a->y1) * w * 2, w * 2); lv_display_flush_ready(d); }
static void show(FILE *o) { lv_obj_invalidate(lv_screen_active()); lv_refr_now(NULL); fwrite(glass, 1, sizeof glass, o); }
int main(int argc, char **v)
{
    lv_init(); lv_display_t *d = lv_display_create(466, 466); lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, strip, NULL, sizeof strip, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, flush);
    s_chat_font = inter_regular_26; s_bubble_r = (lv_font_get_line_height(&s_chat_font) + 2 * CHAT_PAD_V + 1) / 2;
    make_tail(&s_tail_dsc[0], CHAT_C_YOU, false); make_tail(&s_tail_dsc[1], CHAT_C_PAL, true);
    lv_obj_t *scr = lv_screen_active(); FILE *o = fopen(v[1], "wb");
    for (int kind = 0; kind < 6; kind++) {
        s_chat_list = lv_obj_create(scr); lv_obj_remove_style_all(s_chat_list); lv_obj_set_size(s_chat_list, 466, 466);
        lv_obj_set_flex_flow(s_chat_list, LV_FLEX_FLOW_COLUMN); lv_obj_set_flex_align(s_chat_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_top(s_chat_list, 60, 0); lv_obj_set_style_pad_bottom(s_chat_list, 400, 0);
        lv_obj_t *b;
        if (kind < 2) b = chat_card_create(chat_row(KIND_CARD), kind ? "place" : "{\"city\":\"Example\",\"temp\":44,\"cond\":\"Rain\",\"kind\":\"rain\",\"hi\":47,\"lo\":39,\"daily\":[{\"d\":\"Today\",\"k\":\"rain\",\"lo\":39,\"hi\":47}]}");
        else { lv_obj_t *l = bubble("Some made-up words", kind & 1); b = lv_obj_get_parent(l); if (kind > 3) live_look(l, LV_OPA_60); lv_obj_set_style_text_opa(l, 0, 0); }   // (its letters reach into the corner)
        lv_obj_t *tail = lv_obj_get_child(lv_obj_get_parent(b), 0); if (tail == b) tail = NULL;
        for (int bg = 0; bg < 3; bg++) for (int at = 0; at < 3; at++) {
            lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0); lv_obj_set_style_bg_color(scr, lv_color_hex(bg == 1 ? 0xFFFFFF : bg == 2 ? 0x5A4A88 : 0), 0);
            lv_obj_update_layout(scr); lv_obj_scroll_to_y(s_chat_list, at * 13, LV_ANIM_OFF); lv_obj_update_layout(scr);
            lv_area_t a; lv_obj_get_coords(b, &a);
            show(o); if (tail) lv_obj_add_flag(tail, LV_OBJ_FLAG_HIDDEN); show(o); if (tail) lv_obj_remove_flag(tail, LV_OBJ_FLAG_HIDDEN);
            printf("%d %d %d %d %d %d %d %d\n", kind, bg, at, (int)a.x1, (int)a.y1, (int)a.x2, (int)a.y2, s_bubble_r);
        }
        lv_obj_delete(s_chat_list);
    }
    fclose(o); return 0;
}
'''
STUBS = {"bsp/esp-bsp.h": "#define bsp_display_lock(t) ((void)0)\n#define bsp_display_unlock() ((void)0)\n", "esp_log.h": "#define ESP_LOGW(...) ((void)0)\n#define ESP_LOGI(...) ((void)0)\n#define ESP_LOGE(...) ((void)0)\n",
         "esp_heap_caps.h": "#include <stdlib.h>\n#define MALLOC_CAP_SPIRAM 0\n#define heap_caps_malloc(n, c) malloc(n)\n#define heap_caps_calloc(a, b, c) calloc(a, b)\n#define heap_caps_free free\n"}


def render(nav=NAV):
    """[(kind, ground, scroll, x1, y1, x2, y2, r, glass with the tail, glass without)]"""
    def cut(a, b):
        i = nav.index(a)
        return nav[i:nav.index(b, i)]
    code = "#define MALLOC_CAP_SPIRAM 0\n#define ESP_LOGW(...) ((void)0)\n" + "".join(re.findall(r"^#define CHAT_(?:MIC_ROOM|COL_\w+|LIST_W|BUBBLE_\w+|PAD_[HV]|LINE_GAP|GAP_\w+|TAIL_(?:OUT|UP)|C_\w+)\s.*\n", nav, re.M))
    code += cut("enum { KIND_NONE", "\n") + "\n" + H.func(nav, "static lv_obj_t *label(") + H.func(nav, "static lv_obj_t *box(")
    code += "static lv_obj_t *plate(lv_obj_t *row, int r) { return box(row, CHAT_BUBBLE_MAX, 200, r, CHAT_C_PAL); }\n"   # a white card
    code += cut("static void row_room_cb(", "\n") + "\n"
    code += cut("static float s_tail_lap", "// a row's user data: its kind") + "static void regroup(void) {}\n"
    code += "".join(H.func(nav, f) for f in ("static lv_obj_t *chat_row(", "static lv_obj_t *chat_card_create(", "static lv_obj_t *bubble(", "static void live_look("))
    a, inc = H.lib()
    with tempfile.TemporaryDirectory() as t:
        t = Path(t)
        for n, s in STUBS.items():
            (t / n).parent.mkdir(exist_ok=True)
            (t / n).write_text(s)
        (t / "t.c").write_text(PROG.replace("@@CODE@@", code))
        fonts = [H.FW / f"{f}.c" for f in ("inter_regular_26", "inter_regular_80_num", "inter_semibold_22", "inter_regular_22", "inter_semibold_16")]
        subprocess.run(["cc", *inc, f"-I{t}", f"-I{H.FW}", f"-I{CJSON}", t / "t.c", H.FW / "weather_card.c", H.FW / "cam_alert_logic.c", CJSON / "cJSON.c", *fonts, a, "-lm", "-o", t / "t"], check=True)
        out = subprocess.run([t / "t", t / "o"], check=True, capture_output=True, text=True).stdout.splitlines()
        px, n = (t / "o").read_bytes(), 466 * 466 * 2
    g = lambda i: struct.unpack("<%dH" % (466 * 466), px[i * n:(i + 1) * n])  # noqa: E731
    return [(*map(int, l.split()), g(2 * i), g(2 * i + 1)) for i, l in enumerate(out)]


def far(p, q):   # the most any channel differs, in RGB565 steps (green's halved)
    return max(abs((p >> 11) - (q >> 11)), abs((p >> 5 & 63) - (q >> 5 & 63)) // 2, abs((p & 31) - (q & 31)))


@unittest.skipUnless(H.available() and CJSON.exists(), "needs the firmware's LVGL copy and cJSON")
class Seam(unittest.TestCase):
    def test_nothing_between_bubble_and_tail(self):
        rows = render()
        self.assertEqual(len(rows), 54)
        for kind, bg, at, x1, y1, x2, y2, r, on, off in rows:
            if kind < 2:   # a card
                continue
            left = kind in (2, 4)
            px = lambda g, i, j: g[(y2 - j) * 466 + (x1 + i if left else x2 - i)]  # noqa: E731  (in from the tail's side, up from the bottom)
            with self.subTest(kind=kind, ground=bg, scroll=at):
                body = px(on, r + 2, 3)
                worst = max((far(px(on, i, j), body), i, j) for i in range(r) for j in range(r - 1))
                self.assertLessEqual(worst[0], 1)                        # the whole corner is the bubble's own colour
                self.assertLessEqual(far(px(on, -1, 1), body), 1)        # and runs on into the tail
                self.assertEqual(px(on, -14, 1), px(off, -14, 1))        # which ends where it did
                self.assertEqual(px(off, 0, 0), off[0])                  # without its tail: round there, as ever
                same = [(x, y) for y in range(y1, y2 + 1) for x in range(x1, x2 + 1)
                        if on[y * 466 + x] != off[y * 466 + x] and not (y > y2 - r and (x < x1 + r if left else x > x2 - r))]
                self.assertEqual(same, [])                               # the rest, rim and all, untouched

    def test_a_card_has_four_round_corners_and_no_tail(self):   # 31 Dec: whichever card it is, by the one place that makes them
        for kind, bg, at, x1, y1, x2, y2, r, on, off in render():
            if kind > 1:
                continue
            with self.subTest(kind=kind, ground=bg, scroll=at):
                ground, at_ = on[0], lambda x, y: on[y * 466 + x]
                if ground != at_(x1 + r, y1 + 1):   # (white on white shows nothing)
                    for i in range(r):
                        for j in range(r):
                            four = [at_(x1 + i, y1 + j), at_(x2 - i, y1 + j), at_(x1 + i, y2 - j), at_(x2 - i, y2 - j)]
                            self.assertLessEqual(max(far(four[0], p) for p in four), 2, (i, j))   # one corner as the others
                    self.assertEqual(at_(x1, y1), ground)            # round, not square
                self.assertEqual({at_(x, y) for y in range(y1, y2 + 1) for x in [*range(x1), *range(x2 + 1, 466)]}, {ground})   # nothing beside it
        made = NAV[NAV.index("static lv_obj_t *chat_card_create("):]
        self.assertNotIn("tail", made[:made.index("\n}\n")])

    def test_nor_in_a_pictures_baked_shape(self):   # drawings and camera clips: their tail is in the picture's own alpha
        with tempfile.TemporaryDirectory() as t:
            subprocess.run(["cc", "-shared", "-fPIC", "-w", "-I", H.FW, H.FW / "cam_alert_logic.c", "-o", f"{t}/l.so"], check=True)
            alpha = ctypes.CDLL(f"{t}/l.so").media_bubble_alpha
            alpha.restype = ctypes.c_uint8
            for tail in (13, -13):   # left, right
                x = lambda i: 13 + i if tail > 0 else 365 - i  # noqa: E731
                self.assertEqual({alpha(x(i), 273 - j, 379, 274, 28, tail, 24) for i in range(28) for j in range(28)}, {255})


if __name__ == "__main__":
    unittest.main()
