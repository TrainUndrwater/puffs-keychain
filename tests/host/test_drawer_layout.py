"""The app drawer laid out by real LVGL from nav.c's own build_apps(), then measured (owner photos, 20 Dec overlap
 and 7:15 PM everything had to move down: every number in the code looked right
while the pill sat behind the grab bar). DRAWER_PPM=file also writes a picture of it."""
import os
import re
import subprocess
import unittest

import lvgl_host as H

NAV = (H.FW / "nav.c").read_text()
FILES = ("app_icons.c", "icon_music.c", "icon_cameras.c", "icon_guide.c", "icon_gallery.c", "icon_force.c", "icon_alerts.c", "icon_bell.c", "inter_regular_28.c",
         "inter_regular_26.c", "inter_regular_23.c")
DRAG = (H.FW / "ui_drag.c").read_text()


def program():
    f = lambda head: H.func(NAV, head)
    apps = NAV[NAV.index("extern lv_image_dsc_t icon_chat"):]
    tile = apps[:apps.index("\n}\n", apps.index("static lv_obj_t *icon_tile(")) + 3]
    enum = re.search(r"enum \{ TILE_CHAT.*?\};", NAV).group(0)
    return "\n".join(['''#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include "ui_status.h"
#include "drawer_edit_logic.h"
#define UI_PRESS_OWN_HAPTIC LV_OBJ_FLAG_USER_3
''', "\n".join(re.findall(r"#define UI_SHEET_GRAB\w* .*", (H.FW / "ui_drag.h").read_text())), enum, '''
static lv_obj_t *s_home, *s_apps, *s_apps_grid, *s_incog_pill, *s_incog_icon, *s_incog_label;
#define A_BG 0
extern const lv_image_dsc_t icon_bell_40, icon_bell_slash_40;
LV_FONT_DECLARE(inter_regular_28) LV_FONT_DECLARE(inter_regular_26) LV_FONT_DECLARE(inter_regular_23)
static void tile_cb(lv_event_t *e) {} static void incog_cb(lv_event_t *e) {}
static void apps_scroll_end_cb(lv_event_t *e) {} static void camcards_prefetch(void) {} static bool drawer_editing(void) { return false; } static void gallery_early(void) {}
static void ui_press_add(lv_obj_t *o) {} static void ui_press_own_haptic(lv_obj_t *o) {}
static void bell_stop(void) {} static bool audio_incognito(void) { return true; }
static lv_obj_t *s_tile_img[TILES_N], *s_tile_lbl[TILES_N]; static const lv_image_dsc_t *s_tile_src[TILES_N];
static void tile_edit_hook(lv_obj_t *t, int i) {} static void drawer_order_load(void) {}   // (the order: test_drawer_edit.py)
static bool drawer_icon_ready(const lv_image_dsc_t *d) { return d && d->data; }   // (here the makers' arrays: always in)
static uint32_t drawer_icon_tint(const lv_image_dsc_t *d) { return 0x808080; }   // (inflate and fallback: test_icons_deflate.py)
static void watch_attach_tile_badge(lv_obj_t *t) {} static lv_obj_t *s_apps_bg; static void ui_backdrop_text_shadow(lv_obj_t *l) {} static void *nav_chat_bands(void) { return 0; } static void nav_chat_bands_view(lv_obj_t *o) { (void)o; }
static lv_obj_t *ui_backdrop_create(void *b, lv_obj_t *p, int w) { return 0; }   // (the gradient: test_drawer_backdrop.py)
static void ui_meas_scroll(lv_obj_t *o, const char *n) {}   // the tear meter (27 Dec): not measured here
''', f("static lv_obj_t *label(lv_obj_t *parent"), f("static lv_obj_t *box(lv_obj_t *parent"), f("static void at(lv_obj_t *o"),
        f("static lv_obj_t *new_screen(void)"), f("static void incog_show(void)"), tile, f("static void build_apps(void)"),
        H.func(DRAG, "void ui_sheet_grabber(lv_obj_t *sheet, int y)"), '''
static uint8_t fb[466 * 466 * 2];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { lv_display_flush_ready(d); }
static void put(const char *n, lv_obj_t *o) { lv_area_t a; lv_obj_get_coords(o, &a); printf("%s %d %d %d %d\\n", n, (int)a.y1, (int)a.y2 + 1, (int)a.x1, (int)a.x2 + 1); }
int main(int argc, char **argv)
{
    lv_init();
    lv_display_t *d = lv_display_create(466, 466);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, fb, NULL, sizeof(fb), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(d, flush);
    s_home = lv_screen_active();
    lv_obj_remove_style_all(s_home);
    build_apps();
    ui_sheet_grabber(s_apps, UI_SHEET_GRAB_Y);
    lv_obj_remove_flag(s_apps, LV_OBJ_FLAG_HIDDEN);
    lv_obj_scroll_to_y(s_apps_grid, 0, LV_ANIM_OFF);
    lv_obj_update_layout(s_home);
    put("bar", lv_obj_get_child(s_apps, lv_obj_get_child_count(s_apps) - 1));
    put("page", s_apps_grid);
    put("pill", s_incog_pill);
    for (uint32_t i = 0; i < lv_obj_get_child_count(s_apps_grid); i++) {
        lv_obj_t *c = lv_obj_get_child(s_apps_grid, i);
        if (c == s_incog_pill) continue;
        for (uint32_t k = 0; k < lv_obj_get_child_count(c); k++) {   // an app: one unit, its icon and name (22 Dec 8:28 PM)
            lv_obj_t *e = lv_obj_get_child(c, k);
            if (lv_obj_has_flag(e, LV_OBJ_FLAG_HIDDEN)) continue;      // (its wiggle picture)
            put(lv_obj_check_type(e, &lv_label_class) ? lv_label_get_text(e) : "icon", e);
        }
    }
    printf("above %d 0 0 0\\n", (int)lv_obj_get_scroll_top(s_apps_grid));
    if (argc > 1) {   // a stand-in for the status pill, which lives on the top layer
        lv_obj_t *s = box(s_home, 92, UI_PILL_BOTTOM - 16, 15, 0x3A3A3D);
        lv_obj_set_pos(s, 187, 16);
        if (argc > 2) lv_obj_scroll_to_y(s_apps_grid, atoi(argv[2]), LV_ANIM_OFF);
        lv_refr_now(d);
        FILE *o = fopen(argv[1], "wb");
        fprintf(o, "P6 466 466 255\\n");
        for (int i = 0; i < 466 * 466; i++) {
            uint16_t v = ((uint16_t *)fb)[i];
            fputc((v >> 11) << 3, o); fputc(((v >> 5) & 63) << 2, o); fputc((v & 31) << 3, o);
        }
        fclose(o);
    }
    return 0;
}
'''])


@unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
class DrawerLayout(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        out = H.run(program(), *(H.FW / f for f in FILES), args=os.environ.get("DRAWER_PPM", "").split())
        rows = [(n, int(a), int(b), int(x1), int(x2)) for n, a, b, x1, x2 in (l.rsplit(" ", 4) for l in out.splitlines())]
        cls.full = rows
        cls.rows = [r[:3] for r in rows]
        cls.at = {n: (a, b) for n, a, b in cls.rows}
        cls.box = {r[0]: r[1:] for r in rows}

    def test_the_whole_pill_is_below_the_bar(self):
        bar, pill = self.at["bar"], self.at["pill"]
        self.assertEqual(bar, (48, 54))
        self.assertEqual(self.at["above"][0], 0)                # at rest nothing is scrolled off the top
        self.assertGreaterEqual(pill[0], bar[1] + 8)
        self.assertGreaterEqual(pill[0], self.at["page"][0])    # and none of it is cut off
        self.assertEqual(self.at["page"][0], bar[1] + 8)        # scrolled, it stops short of the bar

    def test_last_nights_grid(self):   # 21 Dec: back to the layout of the night before (742b71f)
        icons = [r for r in self.full if r[0] == "icon"]
        self.assertEqual([r[2] - r[1] for r in icons], [100] * 9)
        self.assertEqual([r[4] - r[3] for r in icons], [100] * 9)
        self.assertEqual([r[1] for r in icons], [146] * 3 + [312] * 3 + [478] * 2 + [644])   # one y per row, rows 166 apart; the Gallery and Force a third
        self.assertEqual([(r[3] + r[4]) // 2 for r in icons], [109, 233, 357] * 2 + [233, 357] + [109])   # (before the owner's order is laid out; Notes is left out here)
        self.assertEqual(self.at["pill"], (72, 128))
        for n in ("Chat", "Faces", "Sonos", "Cameras", "Settings", "Guide"):   # name boxes as last night's
            self.assertIn(self.box[n][0], (246, 248, 412, 414), n)

    def test_silent_pill_as_last_night(self):   # bell at the far left, Silent at the right (16 Dec)
        self.assertIn("lv_obj_align(s_incog_icon, LV_ALIGN_LEFT_MID, 18, 0);", NAV)
        self.assertIn("lv_obj_align(s_incog_label, LV_ALIGN_RIGHT_MID, -22, 0);", NAV)

    def test_order(self):   # 21 Dec: no Haptics or Live tile
        self.assertEqual([r[0] for r in self.rows if r[0] in ("Chat", "Faces", "Sonos", "Haptics", "Live", "Settings", "Cameras", "Guide")],
                         ["Chat", "Faces", "Sonos", "Cameras", "Settings", "Guide"])

    def test_names_sit_right_under_their_icons(self):
        icon = next(r for r in self.rows if r[0] == "icon")
        self.assertLessEqual(abs(self.at["Chat"][0] - icon[2]), 1)


if __name__ == "__main__":
    unittest.main()
