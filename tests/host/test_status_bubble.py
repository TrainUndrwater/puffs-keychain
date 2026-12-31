"""The button at the top of Music, and only there (29 and 30 Dec): it hugs its words, grows downward from the top row, and the count of speakers and the chevron are always whole. Real LVGL and
the real font."""
import ctypes
import math
import os
import pathlib
import re
import subprocess
import tempfile
import unittest

import lvgl_host as H

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731
MEASURE = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_char_p)
NOTHING, UPDATING, DRAWING, MUSIC, LOW = range(5)


class Size(ctypes.Structure):
    _fields_ = [(n, ctypes.c_int) for n in ("h", "round", "left", "right", "most")]


class Bubble(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "b.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-Wall", "-Werror", "-o", so, FW / "status_bubble_logic.c", FW / "ui_status_logic.c", "-lm"], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.alone, cls.said = Size.in_dll(cls.L, "SB_ALONE"), Size.in_dll(cls.L, "SB_SAID")
        cls.L.sb_inside.restype = ctypes.c_bool

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_the_shape(self):
        self.assertEqual([[getattr(s, n) for n, _ in Size._fields_] for s in (self.alone, self.said)], [[30, 15, 9, 14, 214], [54, 27, 14, 18, 214]])
        r, w = (int(re.search(rf"#define {n} +(\d+)", (FW / "music.c").read_text() + (FW / "music_logic.h").read_text()).group(1)) for n in ("RING_R", "RING_W"))
        for s in (self.alone, self.said):                        # its corners are 4 px or more off the volume ring
            dx, dy = s.most / 2 - s.round, 233 - 48 - s.round
            self.assertGreaterEqual(r - w / 2 - (dx * dx + dy * dy) ** 0.5 - s.round, 4, (s.h, r, w))
        self.assertEqual([self.L.sb_grown(h) for h in (20, 30, 54, 70)], [0, 0, 1000, 1000])
        self.L.sb_takes.restype = ctypes.c_bool                 # with one row too, a finger has both rows' height
        for w in (100, 214):
            on = lambda x, y: self.L.sb_takes(w, 30, 15, x, y)  # noqa: E731, B023
            self.assertTrue(all(on(w // 2, y) for y in range(54)) and on(30, 50) and on(5, 5) and not on(w // 2, 54) and not on(w // 2, -1) and not on(1, 52) and not on(-1, 20))
        for w, s in ((150, self.alone), (214, self.said)):
            on = lambda x, y: self.L.sb_inside(w, s.h, s.round, x, y)  # noqa: E731, B023
            self.assertTrue(on(w // 2, 0) and on(w // 2, s.h - 1) and on(1, s.h // 2) and on(w - 2, s.h // 2))
            self.assertFalse(on(1, 1) or on(w - 2, 1) or on(1, s.h - 2) or on(w // 2, -1) or on(w // 2, s.h) or on(-1, s.h // 2) or on(w, s.h // 2))

    def test_the_speakers_and_the_words(self):
        w = MEASURE(lambda t: 9 * len(t.decode()))
        def rooms(first, second, n, most=171):
            b = ctypes.create_string_buffer(96)
            self.L.sb_rooms(first and first.encode(), second and second.encode(), n, most, w, b, 96)
            self.assertLessEqual(9 * len(b.value.decode()), most, b.value)
            return b.value.decode()
        self.assertEqual(rooms("Kitchen", None, 1), "Kitchen")
        self.assertEqual(rooms("Kitchen", "Den", 2), "Kitchen, Den")
        self.assertEqual(rooms("Kitchen", None, 2), "Kitchen + 1")
        self.assertEqual(rooms("Kitchen", "Den", 3), "Kitchen + 2")
        self.assertEqual(rooms("Kitchen", "Den", 6), "Kitchen + 5")
        self.assertEqual(rooms("", None, 0), "Speakers")
        self.assertEqual(rooms(None, None, 0), "Speakers")
        for n, more in ((1, ""), (2, " + 1"), (3, " + 2"), (12, " + 11")):
            for name in ("A room with forty letters in its long name"[:40], "Longnamedroomwithoutspaces", "\u00c9l\u00e8ne " * 6, "\u00e9" * 39, "x" * 300):
                self.assertTrue(rooms(name, "The other one with a long name", n).endswith("\u2026" + more), (name, n))
        def say(ways, most):
            b = ctypes.create_string_buffer(64)
            self.L.sb_say(ways.encode(), most, w, b, 64)
            return b.value.decode()
        self.assertEqual((say("Starting...\nStarting", 100), say("Starting...\nStarting", 75), say("Driveway by the gate", 100)), ("Starting...", "Starting", "Driveway b\u2026"))

    def test_each_kind_has_its_icon(self):
        cols = [self.L.sb_colour(k) & 0xFFFFFF for k in range(5)]
        self.assertEqual(cols, [0, 0x8C4BE0, 0xF0872B, 0x2FA653, 0xE5392F])
        c = H.func(read("status_bubble.c"), "static const char *sign(ui_bar_t what)")
        for k in ("UPDATING", "DRAWING", "MUSIC", "LOW"):
            self.assertRegex(c, rf"case UI_BAR_{k}: +return LV_SYMBOL_\w+;")

    def test_home_keeps_its_own(self):      # 29 Dec: the bubble is Music's alone; home says the room as it did
        u, m = read("ui_status.c"), read("music.c")
        self.assertNotRegex(u, r"\bsb_|SB_|status_bubble\.h\"")
        self.assertNotRegex(read("status_bubble.c") + read("status_bubble_logic.h"), r"SB_HOME|sb_back|sb_mask")   # and the grey shape is gone
        a = H.func(u, "static void pill_apply(bool pm, ui_status_batt_t b, bool sil, int hold)")
        self.assertNotIn("s_w_music_room", a)
        self.assertIn("y = PILL_Y;   // the same on home and in every app", a)
        self.assertIn("if (s_w_music_room) mu[0] = 0;", H.func(u, "ui_bar_t ui_status_says(char *out, size_t n, unsigned *version)"))
        self.assertIn('pill_say_as(zero ? "Volume is 0\\nMuted" : at, !zero, NULL);', m)     # at: where it plays
        self.assertIn("ui_status_music(SAY[i], i >= 4, NULL);", read("nav.c"))

    def test_wired(self):
        m = read("music.c")
        self.assertIn('"status_bubble.c" ', read("CMakeLists.txt"))
        b = H.func(m, "static void build_now(lv_obj_t *pg)")
        self.assertIn("sb_music_build(&s_bub, pg);", b)
        self.assertIn("pressable(s_bub.box, chip_cb, NULL);", b)
        # the bubble lies over the ring's top: a turn begun on it is the volume, a tap or a hold stays the bubble's own (31 Dec)
        t = H.func(m, "static void drag_tick(lv_timer_t *t)")
        self.assertIn("rg_own = rg && (sb_music_has(&s_bub, p.x, p.y) ||", t)
        self.assertIn("rg_own ? 0 : ms", t)                 # a hold there never becomes the ring's
        self.assertRegex(t, r"RING_HOLD_SLOP \|\| rg_own\) rg = false;")   # nor a tap
        self.assertEqual(m.count("bubble_tick();"), 2)                                     # as the page is filled (before it slides), and as it's up
        self.assertIn("s_open && !music_moving() && !nav_music_sliding() && nav_music_on_top());", H.func(m, "static void bubble_tick(void)"))   # its size at once in the sliding picture
        art, bottom = int(re.search(r"#define NP_ART_Y +(\d+)", read("music_logic.h"))[1]), int(re.search(r"#define SB_TOP +(\d+)", read("status_bubble_logic.h"))[1]) + self.said.h
        self.assertEqual((int(re.search(r"#define ART_N +(\d+)", m)[1]), '#define ART_SIZE "128"' in m, art - 64 - bottom), (128, True, 8))
        self.assertIn('"128": (128, 0, 1.0)', (FW.parents[1] / "companion" / "puffs_sonos.py").read_text())

    @unittest.skipUnless(H.available(), "no LVGL here")
    def test_on_the_glass(self):
        """Drawn: it hugs its words, nothing's cut, its top stays, and a touch beside it isn't its own."""
        src = r"""
#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
""" + read("status_bubble.c").replace('#include "gesture_physics.h"', """
typedef void (*gp_apply_cb)(void *, int32_t);
typedef void (*gp_done_cb)(void *);
static gp_apply_cb AP; static gp_done_cb DN; static void *OB;
static void gp_spring(void *o, gp_apply_cb a, gp_done_cb d, float f, float t, float v, float r, float z) { OB = o; AP = a; DN = d; a(o, 0); }
void ui_grow_spring(void *o, gp_apply_cb a, gp_done_cb d, float f, float t) { gp_spring(o, a, d, f, t, 0, 0.4f, 0.9f); }
static void gp_spring_stop(void *o) { OB = NULL; }
static bool gp_spring_running(void *o) { return OB == o; }
static void at(int v) { AP(OB, v); if (v == 1000) { void *o = OB; OB = NULL; DN(o); } }
""") + r"""
static uint16_t fb[466 * 466];
static uint8_t buf[466 * 466 * 2];
static void shown(lv_display_t *d, const lv_area_t *a, uint8_t *p)
{
    for (int y = a->y1; y <= a->y2; y++, p += 2 * lv_area_get_width(a)) memcpy(&fb[y * 466 + a->x1], p, 2 * lv_area_get_width(a));
    lv_display_flush_ready(d);
}
static const char *dir;
static int bad;
static void look(sb_music_t *b, const char *name)
{
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(NULL);
    lv_area_t a, p;
    lv_obj_get_coords(b->box, &a);
    bad = 0;
    int left = 999, right = 999, w = lv_area_get_width(&a), h = lv_area_get_height(&a);
    for (int y = 0; y < 466; y++) for (int x = 0; x < 466; x++) if (fb[y * 466 + x] && !sb_inside(w + 4, h + 4, lv_obj_get_style_radius(b->box, 0) + 2, x - a.x1 + 2, y - a.y1 + 2)) bad++;
    for (int k = 0; k < 2; k++) {
        lv_obj_t *l = k ? b->rooms : b->say;
        if (lv_obj_has_flag(l, LV_OBJ_FLAG_HIDDEN)) continue;
        for (uint32_t i = 0; i < lv_obj_get_child_count(l); i++) {
            if (lv_obj_has_flag(lv_obj_get_child(l, i), LV_OBJ_FLAG_HIDDEN)) continue;
            lv_obj_get_coords(lv_obj_get_child(l, i), &p);
            left = LV_MIN(left, p.x1 - a.x1); right = LV_MIN(right, a.x2 - p.x2);
            if (p.y1 < a.y1 || p.y2 > a.y2) bad += 1000;
        }
    }
    lv_obj_t *cv = lv_obj_get_child(b->rooms, -1);
    lv_obj_get_coords(b->rooms, &p);
    printf("%s x %d w %d y %d..%d pads %d %d bad %d chev %d row %d\n", name, a.x1, w, a.y1, a.y2 + 1, left, right, bad, !strcmp(lv_label_get_text(cv), LV_SYMBOL_DOWN), (p.y1 + p.y2) / 2 - a.y1);
    if (*dir) { char q[300]; snprintf(q, sizeof q, "%s/%s.565", dir, name); FILE *f = fopen(q, "wb"); fwrite(fb, 1, sizeof fb, f); fclose(f); }
}
int main(int c, char **v)
{
    dir = c > 1 ? v[1] : "";
    lv_init();
    lv_display_t *d = lv_display_create(466, 466);
    lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, shown);
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    sb_music_t b;
    sb_music_build(&b, scr);
    lv_obj_add_flag(b.box, LV_OBJ_FLAG_CLICKABLE);
    static const struct { const char *a, *b; int n, what; const char *w; } M[] = { { "Kitchen", "", 1, 0, "" }, { "Kitchen", "Den", 2, 0, "" }, { "Living Room", "Den", 6, UI_BAR_MUSIC, "Starting\xE2\x80\xA6\nStarting" },
        { "Longnamedroom upstairs", "The other long name", 2, UI_BAR_DRAWING, "Drawing..." }, { "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW", "", 12, UI_BAR_UPDATING, "Updating..." }, { "Kitchen", "", 1, UI_BAR_LOW, "18%" },
        { "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW", "", 12, 0, "" } };
    for (int i = 0; i < 7; i++) {
        char n[32];
        sb_music_rooms(&b, M[i].a, M[i].b, M[i].n);
        sb_music_say(&b, 0, "", false);
        sb_music_say(&b, M[i].what, M[i].w, false);
        sb_music_zero(&b, i == 5);
        snprintf(n, sizeof n, "music-%d", i);
        printf("said %s | %s\n", M[i].what ? lv_label_get_text(b.say_l) : "", lv_label_get_text(b.rooms_l));
        look(&b, n);
    }
    lv_point_t in = { 233, 88 }, over = { 233, 46 }, corner = { lv_obj_get_x(b.box) + 1, 49 }, under = { 233, 104 };   /* one row up: the row under it is its own too */
    printf("hit %d %d %d %d\n", lv_indev_search_obj(scr, &in) == b.box, lv_indev_search_obj(scr, &over) == b.box, lv_indev_search_obj(scr, &corner) == b.box, lv_indev_search_obj(scr, &under) == b.box);
    sb_music_rooms(&b, "Kitchen", "", 1);
    sb_music_say(&b, UI_BAR_MUSIC, "Starting", true);
    look(&b, "grow-0"); at(400); look(&b, "grow-400"); at(1000); look(&b, "grow-1000");
    sb_music_say(&b, UI_BAR_LOW, "18%", true); look(&b, "other-0"); if (OB) at(1000); look(&b, "other-1000");   /* other words: only they change */
    sb_music_say(&b, UI_BAR_MUSIC, "Starting", true); if (OB) at(1000);
    sb_music_say(&b, 0, "", true);
    look(&b, "shut-0"); at(500);
    sb_music_say(&b, UI_BAR_LOW, "18%", true);      /* turned back half way: from where it is */
    look(&b, "back-0"); at(1000); look(&b, "back-1000");
    sb_music_say(&b, 0, "", true); at(1000); look(&b, "shut-1000");
    lv_obj_delete(b.box); printf("gone %d\n", b.box == NULL && !sb_music_has(&b, 233, 88));
    return 0;
}
"""
        got = H.run(src, FW / "status_bubble_logic.c", FW / "inter_semibold_17.c", args=[os.environ.get("BUBBLE_OUT", "")])
        out = got if isinstance(got, str) else got.decode()
        looks = {x.split()[0]: [int(n) for n in re.findall(r"-?\d+", x.split(" ", 1)[1])] for x in out.splitlines() if re.match(r"(music|grow|other|shut|back)-", x)}
        self.assertEqual(len(looks), 16)
        for name, (x, w, top, bottom, left, right, bad, chev, row) in looks.items():
            self.assertEqual((top, chev), (48, 1), name)                  # the top never moves, the chevron is there
            self.assertLessEqual(abs(2 * x + w - 466), 1, name)
            if name.startswith("music") or name.endswith("1000"):
                two = name in ("music-2", "music-3", "music-4", "music-5", "grow-1000", "other-1000", "back-1000")
                s = self.said if two else self.alone
                self.assertEqual((bottom - top, bad, row), (s.h, 0, 38 if two else 14), (name, out))   # alone: in the top row
                self.assertLessEqual(w, s.most, name)
                self.assertTrue(abs(left - s.left) <= 1 and abs(right - s.right) <= 1, (name, left, right))   # it hugs them
        self.assertEqual(looks["grow-0"][:4], looks["shut-1000"][:4])     # it grows from its size, and comes back to it
        self.assertTrue(looks["shut-1000"][3] < looks["grow-400"][3] < looks["grow-1000"][3] and looks["shut-0"][:4] == looks["grow-1000"][:4])
        self.assertTrue(looks["shut-1000"][3] < looks["back-0"][3] < looks["shut-0"][3])
        self.assertTrue(14 < looks["grow-400"][8] < 38)                   # one line that slides
        self.assertEqual(looks["other-0"][:4] + looks["other-1000"][:4], looks["grow-1000"][:4] * 2)   # other words: neither smaller nor larger
        said = [x[5:] for x in out.splitlines() if x.startswith("said")]
        self.assertEqual(said[0:3], [" | Kitchen", " | Kitchen, Den", "Starting\u2026 | Living Room + 5"])
        self.assertTrue(said[3].endswith("\u2026 + 1") and said[4].endswith("\u2026 + 11") and said[6].endswith("\u2026 + 11"), said)
        self.assertIn("hit 1 0 0 0", out)
        self.assertIn("gone 1", out)


if __name__ == "__main__":
    unittest.main()
