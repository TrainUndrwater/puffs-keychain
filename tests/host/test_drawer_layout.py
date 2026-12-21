"""The app drawer laid out by real LVGL from nav.c's own build_apps(), then measured (owner photos, 20 Dec 7:07 PM "Don't
like this overlap" and 7:15 PM "Wrong direction. Everything needs to move down": every number in the code looked right
while the pill sat behind the grab bar). DRAWER_PPM=file also writes a picture of it."""
import os
import re
import subprocess
import unittest

import lvgl_host as H

NAV = (H.FW / "nav.c").read_text()
DRAG = (H.FW / "ui_drag.c").read_text()


def program():
    f = lambda head: H.func(NAV, head)
    apps = NAV[NAV.index("extern const lv_image_dsc_t icon_chat"):]
    tile = apps[:apps.index("\n}\n", apps.index("static lv_obj_t *icon_tile(")) + 3]
    enum = re.search(r"enum \{ TILE_CHAT.*?\};", NAV).group(0)
    return "\n".join(['''#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include "ui_status.h"
#define UI_PRESS_OWN_HAPTIC LV_OBJ_FLAG_USER_3
''', "\n".join(re.findall(r"#define UI_SHEET_GRAB\w* .*", (H.FW / "ui_drag.h").read_text())), enum, '''
static lv_obj_t *s_home, *s_apps, *s_apps_grid, *s_incog_pill, *s_incog_icon, *s_incog_label;
#define A_BG 0
extern const lv_image_dsc_t icon_bell_40, icon_bell_slash_40;
LV_FONT_DECLARE(inter_regular_28) LV_FONT_DECLARE(inter_regular_26)
static void tile_cb(lv_event_t *e) {} static void incog_cb(lv_event_t *e) {}
static void apps_scroll_end_cb(lv_event_t *e) {} static void camcards_prefetch(void) {}
static void ui_press_add(lv_obj_t *o) {} static void ui_press_own_haptic(lv_obj_t *o) {}
static void bell_stop(void) {} static bool audio_incognito(void) { return true; }
''', f("static lv_obj_t *label(lv_obj_t *parent"), f("static lv_obj_t *box(lv_obj_t *parent"), f("static void at(lv_obj_t *o"),
        f("static lv_obj_t *new_screen(void)"), f("static void incog_show(void)"), tile, f("static void build_apps(void)"),
        H.func(DRAG, "void ui_sheet_grabber(lv_obj_t *sheet, int y)"), '''
static uint8_t fb[466 * 466 * 2];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { lv_display_flush_ready(d); }
static void put(const char *n, lv_obj_t *o) { lv_area_t a; lv_obj_get_coords(o, &a); printf("%s %d %d\\n", n, (int)a.y1, (int)a.y2 + 1); }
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
        put(lv_obj_check_type(c, &lv_label_class) ? lv_label_get_text(c) : "icon", c);
    }
    printf("above %d 0\\n", (int)lv_obj_get_scroll_top(s_apps_grid));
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
        out = H.run(program(), *(H.FW / f for f in ("app_icons.c", "icon_music.c", "icon_haptics.c", "icon_cameras.c", "icon_guide.c",
                    "icon_bell.c", "inter_regular_28.c", "inter_regular_26.c")), args=os.environ.get("DRAWER_PPM", "").split())
        cls.rows = [(n, int(a), int(b)) for n, a, b in (l.rsplit(" ", 2) for l in out.splitlines())]
        cls.at = {n: (a, b) for n, a, b in cls.rows}

    def test_the_whole_pill_is_below_the_bar(self):
        bar, pill = self.at["bar"], self.at["pill"]
        self.assertEqual(bar, (48, 54))
        self.assertEqual(self.at["above"][0], 0)                # at rest nothing is scrolled off the top
        self.assertGreaterEqual(pill[0], bar[1] + 8)
        self.assertGreaterEqual(pill[0], self.at["page"][0])    # and none of it is cut off
        self.assertEqual(self.at["page"][0], bar[1] + 8)        # scrolled, it stops short of the bar

    def test_equal_gaps(self):   # bar -> pill -> icons (owner, 19 Dec 7:48 AM: "make the distance equal")
        icons = [r for r in self.rows if r[0] == "icon"]
        self.assertEqual(self.at["pill"][0] - self.at["bar"][1], icons[0][1] - self.at["pill"][1])
        self.assertEqual([r[1] - icons[0][1] for r in icons], [0, 0, 0, 166, 166, 166, 332])

    def test_order(self):   # owner, 20 Dec 7:35 PM: Haptics and Sonos trade places
        self.assertEqual([r[0] for r in self.rows if r[0] in ("Chat", "Characters", "Sonos", "Haptics", "Settings", "Cameras", "Guide")],
                         ["Chat", "Characters", "Sonos", "Haptics", "Settings", "Cameras", "Guide"])

    def test_names_sit_right_under_their_icons(self):
        icon = next(r for r in self.rows if r[0] == "icon")
        self.assertLessEqual(abs(self.at["Chat"][0] - icon[2]), 1)


if __name__ == "__main__":
    unittest.main()
