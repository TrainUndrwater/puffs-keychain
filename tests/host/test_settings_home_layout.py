"""Settings home laid out by real LVGL from nav.c's own code (the scroll setup and the home part of build_settings,
m_group / m_row / m_link, pal_card_build, pal_row_bake, bat_bar_show), then measured on the round glass (owner photo,
21 Dec: the Display row's round icon was cut off by the left edge, and the character picture showed only the top of
the dog's head). Every row's icon and chevron, the character card's picture and chevron, and the battery bar's "100%"
and bolt must sit inside the 466 px circle wherever the row can be seen: at rest, and at every scroll position where
the row is wholly between the grab bar's line (UI_SHEET_TOP) and the close strip (the list's bottom padding).
SETTINGS_PPM=file writes a picture of the page at rest, the round glass applied; SETTINGS_NAV=file renders another nav.c
(an older commit, for a before picture); SETTINGS_STILL=<idle.bin> uses a pal's real still (else a drawn pal)."""
import os
import re
import struct
import tempfile
import unittest
from pathlib import Path

import lvgl_host as H

NAV = Path(os.environ.get("SETTINGS_NAV") or H.FW / "nav.c").read_text()
FONTS = ("inter_semibold_16.c", "inter_regular_28.c", "inter_semibold_27.c", "inter_regular_22.c", "inter_semibold_20.c",
         "inter_semibold_22.c", "inter_bold_28.c", "ui_status_logic.c", "pals_logic.c")


def between(a, b):
    i = NAV.index(a)
    return NAV[i:NAV.index(b, i)]


def program():
    f = lambda head: H.func(NAV, head)
    defs = "\n".join(re.findall(r"^#define (?:M_|SET_GRAY|SET_CARD_BG)\w* .*$", NAV, re.M))
    return "\n".join(['''#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>
#include <math.h>
#include "ui_status.h"
#include "ui_status_logic.h"
#include "pals_logic.h"
void lv_image_cache_drop(const void *src);   /* in the firmware's lvgl.h, not the host's */
#define MALLOC_CAP_SPIRAM 0
#define heap_caps_malloc(n, c) malloc(n)
#define heap_caps_free free
#define ESP_LOGW(...)
#define ESP_LOGI(...)
LV_FONT_DECLARE(inter_semibold_16) LV_FONT_DECLARE(inter_regular_28) LV_FONT_DECLARE(inter_semibold_27)
LV_FONT_DECLARE(inter_regular_22) LV_FONT_DECLARE(inter_semibold_20) LV_FONT_DECLARE(inter_semibold_22) LV_FONT_DECLARE(inter_bold_28)
''', re.search(r"enum \{ MP_HOME.*?\};", NAV).group(0), re.search(r"enum \{ TILE_CHAT.*?\};", NAV).group(0), defs, '''
static lv_obj_t *s_home, *s_settings, *s_set_scroll, *s_ai_val;
static int s_m_back;
static void ui_sheet_title(lv_obj_t *o) {}   // its fade: test_sheet_title.py
static void ui_page_follow_back(lv_obj_t *o, const void *b) {}
static void ui_arcbar_attach(lv_obj_t *o) {}
static void ui_meas_scroll(lv_obj_t *o, const char *n) {}   // the tear meter (27 Dec): not measured here
static void ui_arcbar_set_light(lv_obj_t *o, bool l) {}
static void set_scroll_cb(lv_event_t *e) {} static void m_gesture_cb(lv_event_t *e) {} static void m_open_cb(lv_event_t *e) {}
static void haptics_row_cb(lv_event_t *e) {} static void m_back_cb(lv_event_t *e) {} static void tile_open(int w) {}
static void ui_press_click(lv_obj_t *o) {} static bool voices_gpt(void) { return false; }
static lv_obj_t *ui_back_button(lv_obj_t *h, const lv_font_t *f, uint32_t c, const char *t, lv_event_cb_t cb, void *u, lv_obj_t **o) { return NULL; }
static void set_if_changed(lv_obj_t *l, const char *t) { lv_label_set_text(l, t); }
static void set_fmt_if_changed(lv_obj_t *l, const char *fmt, ...) { char b[32]; va_list a; va_start(a, fmt); vsnprintf(b, sizeof b, fmt, a); va_end(a); lv_label_set_text(l, b); }
typedef struct { bool battery, charging; int percent; } power_status_t;
typedef struct { bool fresh; power_status_t st; } power_detail_t;
static const char *s_still_path;
static const char *sprites_pal(void) { return "dog"; }
static const char *sprites_face(void) { return "dog"; }
static bool sprites_active(void) { return true; }
static void pal_display_name(const char *d, char *o, size_t n) { snprintf(o, n, "Dog"); }
static uint8_t *sprites_load_still(const char *pal, int *w, int *h)   /* the first frame of a PSPR file, or a drawn pal */
{
    FILE *f = s_still_path ? fopen(s_still_path, "rb") : NULL;
    uint8_t hd[14];
    if (f && fread(hd, 14, 1, f) == 1) {
        *w = hd[6] | hd[7] << 8; *h = hd[8] | hd[9] << 8;
        uint16_t *px = calloc((size_t)*w * *h, 2);
        if (hd[4] == 2) {
            uint8_t l[4], rh[4];
            fread(l, 4, 1, f);
            for (int y = 0; y < *h; y++) {
                fread(rh, 4, 1, f);
                int x0 = rh[0] | rh[1] << 8, n = rh[2] | rh[3] << 8;
                fread(px + y * *w + x0, 2, n, f);
            }
        } else fread(px, 2, (size_t)*w * *h, f);
        fclose(f);
        return (uint8_t *)px;
    }
    *w = *h = 380;
    uint16_t *px = calloc(380 * 380, 2);
    for (int y = 0; y < 380; y++) for (int x = 0; x < 380; x++) {
        int dx = x - 190, dy = y - 140;
        if (dx * dx + dy * dy < 90 * 90) px[y * 380 + x] = (dx + 30) * (dx + 30) + (dy + 20) * (dy + 20) < 100 || (dx - 30) * (dx - 30) + (dy + 20) * (dy + 20) < 100 ? 0 : 0xFD20;
        else if (y > 230 && abs(dx) < 120) px[y * 380 + x] = 0xC618;
    }
    return (uint8_t *)px;
}
''', f("static lv_obj_t *label(lv_obj_t *parent"), f("static lv_obj_t *box(lv_obj_t *parent"), f("static lv_obj_t *new_screen(void)"),
        between("#define PAL_ROW_PIC", "static void pal_display_name("), f("static void pal_row_face(bool picture)"),
        f("static void pal_row_words(void)"), f("static void pal_row_again(void)"), f("static void pal_row_bake(void)"),
        "static lv_obj_t *s_mpage[MP_COUNT];\n", between("static lv_obj_t *s_m_grp;", "static lv_obj_t *m_group("),
        f("static lv_obj_t *m_group(lv_obj_t *pg"), f("static uint32_t m_tile_color(const char *sym)"), f("static lv_obj_t *m_page(void)"),
        f("static void m_title(lv_obj_t *pg"), f("static lv_obj_t *m_row(lv_obj_t *pg"), f("static lv_obj_t *m_value(lv_obj_t *r"),
        f("static lv_obj_t *m_link(lv_obj_t *pg"),
        between("// Settings' character card", "// Only a change of the percent"), f("static void bat_bar_draw(int pct, int chg)\n{"), f("static void bat_bar_show(const power_detail_t *d)"),
        "static void build_home(void)\n{\n" + "    lv_obj_t *panel = s_settings = new_screen();\n" + between("    lv_obj_set_style_bg_color(panel, lv_color_black(), 0);\n    s_set_scroll", "    mem_mark(\"settings built\");")
        + between("    lv_obj_t *r, *pg = s_mpage[MP_HOME] = m_page();", "    s_m_round = false;\n") + "    s_m_round = false;\n}\n", r'''
static uint16_t fb[466 * 466];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { lv_display_flush_ready(d); }
#define N_EL 40
static struct { const char *name; lv_obj_t *o, *zone; double rest, worst; int seen, worst_y; } el[N_EL];
static int n_el;
static void track(const char *name, lv_obj_t *o, lv_obj_t *zone) { if (o && n_el < N_EL) { el[n_el].name = name; el[n_el].o = o; el[n_el].zone = zone; el[n_el].worst = 1e9; n_el++; } }
static int ink(uint16_t c)   /* differs from the card (0x1C1C1E) and from black */
{
    int r = (c >> 11) << 3, g = ((c >> 5) & 63) << 2, b = (c & 31) << 3;
    return abs(r - 0x1C) + abs(g - 0x1C) + abs(b - 0x1E) > 30 && r + g + b > 40;
}
static double margin(lv_obj_t *o)   /* px from the object's farthest ink pixel to the round edge; 999: no ink */
{
    lv_area_t a; lv_obj_get_coords(o, &a);
    double far = -1;
    for (int y = a.y1 < 0 ? 0 : a.y1; y <= a.y2 && y < 466; y++)
        for (int x = a.x1 < 0 ? 0 : a.x1; x <= a.x2 && x < 466; x++)
            if (ink(fb[y * 466 + x])) { double d = hypot(x + 0.5 - 233, y + 0.5 - 233); if (d > far) far = d; }
    return far < 0 ? 999 : 233 - far;
}
static void shoot(const char *path)
{
    FILE *o = fopen(path, "wb");
    fprintf(o, "P6 466 466 255\n");
    for (int i = 0; i < 466 * 466; i++) {
        uint16_t v = fb[i];
        int x = i % 466, y = i / 466;
        double d = hypot(x + 0.5 - 233, y + 0.5 - 233), k = d <= 232.5 ? 1 : d >= 233.5 ? 0 : 233.5 - d;
        fputc((int)(((v >> 11) << 3) * k), o); fputc((int)((((v >> 5) & 63) << 2) * k), o); fputc((int)(((v & 31) << 3) * k), o);
    }
    fclose(o);
}
int main(int argc, char **argv)
{
    s_still_path = getenv("SETTINGS_STILL");
    lv_init();
    lv_display_t *d = lv_display_create(466, 466);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, fb, NULL, sizeof(fb), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(d, flush);
    s_home = lv_screen_active();
    lv_obj_remove_style_all(s_home);
    lv_obj_set_style_bg_color(s_home, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_home, LV_OPA_COVER, 0);
    build_home();
    lv_obj_remove_flag(s_settings, LV_OBJ_FLAG_HIDDEN);
    pal_row_bake();
    bat_bar_show(&(power_detail_t){ .fresh = true, .st = { .battery = true, .charging = true, .percent = 100 } });
    lv_obj_update_layout(s_home);
    lv_obj_t *pg = s_mpage[MP_HOME];
    lv_obj_t *card = NULL;
    for (uint32_t i = 0; i < lv_obj_get_child_count(pg); i++) {
        lv_obj_t *g = lv_obj_get_child(pg, i);
        if (lv_obj_get_child_count(g) == 0 || lv_obj_check_type(g, &lv_label_class)) continue;
        if (!card && lv_obj_get_child(g, 0) == lv_obj_get_parent(s_pal_row_img)) {   /* the character card */
            card = g;
            lv_obj_t *top = lv_obj_get_child(g, 0), *bot = lv_obj_get_child(g, 1);
            track("card picture", s_pal_row_img, top);
            track("card chevron", lv_obj_get_child(top, lv_obj_get_child_count(top) - 1), top);
            track("battery %", s_bb_val, bot);
            track("battery bolt", s_bb_bolt, bot);
            continue;
        }
        for (uint32_t j = 0; j < lv_obj_get_child_count(g); j++) {
            lv_obj_t *r = lv_obj_get_child(g, j);
            const char *name = "?";
            lv_obj_t *tile = NULL, *chev = NULL, *val = NULL;
            for (uint32_t k = 0; k < lv_obj_get_child_count(r); k++) {
                lv_obj_t *c = lv_obj_get_child(r, k);
                if (!lv_obj_check_type(c, &lv_label_class)) { tile = c; continue; }
                const char *t = lv_label_get_text(c);
                if (!strcmp(t, LV_SYMBOL_RIGHT)) chev = c;
                else if (name[0] == '?') name = t;
                else val = c;
            }
            char *n1 = malloc(64), *n2 = malloc(64), *n3 = malloc(64);
            snprintf(n1, 64, "%s icon", name); snprintf(n2, 64, "%s chevron", name); snprintf(n3, 64, "%s value", name);
            track(n1, tile, r); track(n2, chev, r); track(n3, val, r);
        }
    }
    int top_line = UI_SHEET_TOP, bottom_line = 466 - lv_obj_get_style_pad_bottom(s_set_scroll, 0);
    lv_obj_scroll_to_y(s_set_scroll, 9999, LV_ANIM_OFF);
    lv_obj_update_layout(s_home);
    int max_scroll = lv_obj_get_scroll_y(s_set_scroll);
    for (int s = 0; s <= max_scroll; s += 2) {
        lv_obj_scroll_to_y(s_set_scroll, s, LV_ANIM_OFF);
        lv_obj_update_layout(s_home);
        lv_refr_now(d);
        if (s == 0 && argc > 1) shoot(argv[1]);
        for (int i = 0; i < n_el; i++) {
            lv_area_t z; lv_obj_get_coords(el[i].zone, &z);
            bool in = z.y1 >= top_line && z.y2 + 1 <= bottom_line;
            if (s == 0) el[i].rest = z.y1 < bottom_line ? margin(el[i].o) : 999;
            if (!in) continue;
            double m = margin(el[i].o);
            el[i].seen++;
            if (m < el[i].worst) { el[i].worst = m; el[i].worst_y = z.y1; }
        }
    }
    lv_obj_scroll_to_y(s_set_scroll, 0, LV_ANIM_OFF);
    lv_obj_update_layout(s_home);
    lv_area_t a; lv_obj_get_coords(card, &a);
    printf("@card %d %d %d %d %d\n", a.x1, a.y1, a.x2 + 1, a.y2 + 1, (int)lv_color_to_u32(lv_obj_get_style_bg_color(card, 0)) & 0xFFFFFF);
    lv_refr_now(d);
    printf("@cardpx %d\n", fb[(a.y1 + 60) * 466 + a.x2 - 8]);
    printf("@scroll %d %d %d\n", max_scroll, top_line, bottom_line);
    for (int i = 0; i < n_el; i++)
        printf("%s|%.1f|%.1f|%d|%d\n", el[i].name, el[i].rest, el[i].seen ? el[i].worst : 999, el[i].seen, el[i].worst_y);
    return 0;
}
'''])


def measure(ppm=None):
    out = H.run(program(), *(H.FW / f for f in FONTS), args=[ppm] if ppm else [])
    info, rows = {}, {}
    for line in out.splitlines():
        if line.startswith("@"):
            k, *v = line[1:].split()
            info[k] = list(map(int, v))
        else:
            n, rest, worst, seen, y = line.split("|")
            rows[n] = (float(rest), float(worst), int(seen), int(y))
    return info, rows


@unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
class SettingsHome(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.info, cls.rows = measure(os.environ.get("SETTINGS_PPM"))
        if os.environ.get("SETTINGS_PRINT"):
            print("\n@", cls.info)
            for n, v in cls.rows.items():
                print(f"{n:24s} rest {v[0]:6.1f}  worst {v[1]:6.1f} over {v[2]} positions (row top {v[3]})")

    def test_every_row_icon_and_chevron_inside_the_circle(self):
        names = [n for n in self.rows if n.endswith(" icon") or n.endswith(" chevron")]
        for row in ("Display", "AI", "Sound & voice", "Haptics", "General"):
            self.assertIn(f"{row} icon", names)
            self.assertIn(f"{row} chevron", names)
        for n in names:
            rest, worst, seen, _ = self.rows[n]
            with self.subTest(n):
                self.assertGreater(seen, 0)        # each row is seen whole somewhere in the scroll
                self.assertGreaterEqual(rest, 2)   # at rest (999: under the close strip)
                self.assertGreaterEqual(worst, 2)  # and wherever it is wholly in view

    def test_card_picture_chevron_and_battery_inside_the_circle(self):
        for n in ("card picture", "card chevron", "battery %", "battery bolt", "AI value"):
            rest, worst, seen, _ = self.rows[n]
            with self.subTest(n):
                self.assertGreater(seen, 0)
                self.assertGreaterEqual(rest, 2)
                self.assertGreaterEqual(worst, 2)

    def test_the_rows_at_rest_are_above_the_close_strip(self):   # the Display row was half under it (21 Dec)
        self.assertNotEqual(self.rows["Display icon"][0], 999)

    def test_the_card_fill_shows(self):
        card = self.info["card"]
        self.assertEqual(card[4], 0x1C1C1E)
        px = self.info["cardpx"][0]
        self.assertEqual(((px >> 11) << 3, ((px >> 5) & 63) << 2, (px & 31) << 3), (0x18, 0x1C, 0x18))   # 0x1C1C1E in RGB565

    def test_the_picture_is_a_filled_circle(self):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "s.ppm")
            measure(p)
            b = Path(p).read_bytes()
        b = b[b.index(b"255\n") + 4:]
        # the picture is a filled circle: round its edge (36..40 px out) much of it is the fill (0x3A5460), not the
        # card or black, wherever the pal itself doesn't reach
        rgb = lambda x, y: tuple(b[(y * 466 + x) * 3:(y * 466 + x) * 3 + 3])
        card = self.info["card"]
        cx, cy = card[0] + 14 + 42, card[1] + (self.top_h() - 84) // 2 + 42
        ring = [(x, y) for y in range(cy - 42, cy + 42) for x in range(cx - 42, cx + 42) if 36 <= ((x - cx) ** 2 + (y - cy) ** 2) ** 0.5 < 40]
        fill = [p for p in ring if max(abs(a - e) for a, e in zip(rgb(*p), (0x38, 0x54, 0x60))) <= 8]
        self.assertGreater(len(fill), len(ring) // 5)

    def top_h(self):
        return int(re.search(r"#define PAL_CARD_TOP (\d+)", NAV).group(1))


if __name__ == "__main__":
    unittest.main()
