"""Hold home to choose a face (29 Dec): the hold told apart from a pull and a tap, the card the same picture as home, and
the feature in the build."""
import pathlib
import re
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731
PROG = r"""
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "home_picker_logic.h"
static uint16_t px[380][456], home[466][466], part[466][466], card[HP_BOX][HP_BOX], glass[466][466];
static uint8_t ink[120][300];
static bool lit(uint16_t c) { return (c >> 11) > 3 || ((c >> 5) & 63) > 7 || (c & 31) > 3; }
int main(void) {
    /* the hold */
    assert(HP_HOLD_MS == 230 && HP_READY_MS == 160 && HP_TAP_MS == 300);
    assert(hp_hold(229, 0, 0, 0, true) == HP_WAIT && hp_hold(300, 7, -7, 2, true) == HP_OPEN);
    // carried in the hand (29 Dec 5:15 PM): a thumb at the edge, or the case moving; the middle and a still case as ever
    assert(hp_refuse(233, 233, -1) == HP_FINE && hp_refuse(192, 261, 60) == HP_FINE && hp_refuse(233, 60, 0) == HP_FINE);
    assert(hp_refuse(20, 233, 0) == HP_AT_EDGE && hp_refuse(233, 450, 0) == HP_AT_EDGE && hp_refuse(80, 80, 0) == HP_AT_EDGE);
    assert(hp_refuse(233, 233, HP_CASE_MG) == HP_FINE && hp_refuse(233, 233, HP_CASE_MG + 1) == HP_CARRIED);
    assert(hp_hold(100, 0, 8, 8, true) == HP_OFF && hp_hold(500, -8, 0, 0, true) == HP_OFF && hp_hold(500, 0, 0, 0, false) == HP_OFF);
    /* as nav.c looks at a finger: a slow pull whose first 8 px come late never opens it; a shaky still one does, a bit later */
    for (int speed = 45; speed <= 200; speed += 5) {                  /* px/s */
        hp_hold_t h = HP_WAIT; int last = 0;
        for (int t = HP_READY_MS; h == HP_WAIT && t < 2000; t += HP_LOOK_MS) {
            int y = speed * t / 1000;
            h = hp_hold(t, 0, y, y - last, true); last = y;
        }
        assert(h == HP_OFF);
    }
    assert(hp_hold(300, 4, 0, 4, true) == HP_WAIT && hp_hold(370, 5, 0, 1, true) == HP_OPEN);
    /* the let-go: a tap, a neighbour's, beside them all; a swipe brings the next from the side it came */
    assert(hp_let_go(0, 0, 233, HP_CY) == HP_PICK && hp_let_go(0, 7, 233, 120) == HP_PICK);
    assert(hp_let_go(0, 0, 20, 243) == -1 && hp_let_go(0, 0, 450, 243) == 1 && hp_let_go(0, 0, 233, 440) == 0);
    assert(hp_let_go(-1, 60, 0, 0) == 1 && hp_let_go(1, 60, 0, 0) == -1 && hp_let_go(0, 60, 233, HP_CY) == 0);
    assert(hp_next(0, -1, 12) == 11 && hp_next(11, 1, 12) == 0 && hp_next(0, 1, 1) == 0 && hp_next(0, 1, 0) == 0);
    assert(hp_pitch(HP_K) == HP_PITCH && 233 + hp_pitch(256) - HP_R > 466);      /* the neighbours start off the glass */

    /* a face: a block standing in front of the clock's lower half */
    for (int y = 40; y < 380; y++) for (int x = 100; x < 400; x++) px[y][x] = (uint16_t)(0x8410 + (x ^ y) % 7);
    memset(ink, 255, sizeof ink);
    hp_face_t f = { &px[0][0], 456, 380, 249, 40, 256, 126, -6 };
    hp_clock_t c = { &ink[0][0], 300, 120, 83, 60, 10, 110, 0xD6D6DC, 0x9E9EA8 };
    hp_rect_t all = { 0, 0, 465, 465 };
    hp_draw(&home[0][0], 466, 0, 0, all, &f, &c, 233, 233, 256, 0, false);
    /* full size is home's own picture: pixel for pixel the frame at its place, the clock only above its outline */
    int fx = 233 - 6 - 249, fy = 126 - 40;
    for (int y = 20; y < 446; y++) for (int x = 60; x < 406; x++) {
        if ((x - 233) * (x - 233) + (y - 233) * (y - 233) > 230 * 230) continue;
        int sx = x - fx, sy = y - fy;
        uint16_t s = sx >= 0 && sx < 456 && sy >= 0 && sy < 380 ? px[sy][sx] : 0;
        bool clock = x >= 83 && x < 383 && y >= 60 && y < 180, behind = sx >= 100 && sx < 400 && y >= 126;
        if (clock && !behind) assert(home[y][x] != 0 && home[y][x] != s);
        else assert(home[y][x] == s);
    }
    /* in strips it comes out as in one */
    for (int y = 0; y < 466; y += 37) {
        hp_rect_t r = { 0, y, 465, y + 36 > 465 ? 465 : y + 36 };
        hp_draw(&part[y][0], 466, 0, y, r, &f, &c, 233, 233, 256, 0, false);
    }
    assert(!memcmp(part, home, sizeof home));
    /* the card: home at 62 %: the outline where home has it, within 2 px */
    hp_rect_t cb = { 0, 0, HP_BOX - 1, HP_BOX - 1 };
    hp_draw(&card[0][0], HP_BOX, 0, 0, cb, &f, &c, HP_BOX / 2, HP_BOX / 2, HP_K, 256, true);
    int m = HP_BOX / 2;
    for (int y = -120; y <= 120; y += 3) for (int x = -70; x <= 70; x += 3) {
        int hx = 233 + x * 256 / HP_K, hy = 233 + y * 256 / HP_K;
        bool same = true;
        for (int d = -3; d <= 3; d++) if (lit(home[hy + d][hx]) != lit(home[hy][hx]) || lit(home[hy][hx + d]) != lit(home[hy][hx])) same = false;
        if (same) assert(lit(card[m + y][m + x]) == lit(home[hy][hx]));
    }
    assert(card[m - HP_R + 1][m] && card[m][m + HP_R - 1] && !card[0][0] && !card[HP_BOX - 1][HP_BOX - 1]);   /* its ring; nothing outside */
    /* sliding: the ready card lands where the drawn one is, half off the glass too */
    hp_draw(&glass[0][0], 466, 0, 0, all, &f, &c, HP_CX, HP_CY, HP_K, 256, true);
    memset(part, 0, sizeof part);
    hp_blit(&part[0][0], 466, 0, 0, all, &card[0][0], HP_CX, HP_CY);
    int off = 0;
    for (int y = 0; y < 466; y++) for (int x = 0; x < 466; x++) off += part[y][x] != glass[y][x];
    assert(off < 40);
    for (int x = -300; x < 800; x += 13) hp_blit(&part[0][0], 466, 0, 0, all, &card[0][0], x, HP_CY);
    /* a changed part of the frame: all it can change on the card is inside the box */
    memcpy(part, glass, sizeof part);
    for (int y = 200; y < 230; y++) for (int x = 150; x < 190; x++) px[y][x] = 0xF800;
    hp_draw(&glass[0][0], 466, 0, 0, all, &f, &c, HP_CX, HP_CY, HP_K, 256, true);
    hp_rect_t b = hp_box(&f, 150, 200, 190, 230, HP_CX, HP_CY, HP_K);
    int in = 0;
    for (int y = 0; y < 466; y++) for (int x = 0; x < 466; x++) if (part[y][x] != glass[y][x]) { in++; assert(x >= b.x1 && x <= b.x2 && y >= b.y1 && y <= b.y2); }
    assert(in > 300 && b.x2 - b.x1 < 34 && b.y2 - b.y1 < 28);
    /* every size on the way, odd places, no face, no time: nothing out of its bounds (the sanitizers look) */
    for (int k = HP_K; k <= 256; k += 3) for (int s = 100; s <= 400; s += 60) {
        hp_face_t g = f; g.scale = s; g.top = s - 200; g.dx = s / 4 - 50;
        hp_draw(&glass[0][0], 466, 0, 0, all, &g, &c, 233 + s - 250, 243, k, k, k & 1);
    }
    hp_draw(&glass[0][0], 466, 0, 0, all, NULL, NULL, 233, 243, 200, 100, true);
    hp_draw_empty(&glass[0][0], 466, 0, 0, all, -40, 243, HP_K);

    /* a drawing: it fills the glass, the clock on top of it with its shadow; the picker's full size is home's own picture */
    static uint16_t pic[464][464];
    static uint8_t shade[HP_SHADE_W * HP_SHADE_H], tmp[HP_SHADE_W * HP_SHADE_H];
    for (int y = 0; y < 464; y++) for (int x = 0; x < 464; x++) pic[y][x] = (uint16_t)(0x8410 + (x * 3 ^ y) % 9);
    memset(ink, 0, sizeof ink);
    for (int y = 30; y < 90; y++) for (int x = 40; x < 260; x++) ink[y][x] = 255;
    hp_clock_t w = { &ink[0][0], 300, 120, 83, 60, 10, 110, 0xFFFFFF, 0xFFFFFF, NULL };
    hp_shade_make(&w, shade, tmp);
    w.shade = shade;
    hp_face_t g = { &pic[0][0], 464, 464, 232, 0, 256, 1, 0, true };
    memset(home, 0, sizeof home);
    for (int y = 0; y < 464; y++) memcpy(&home[y + 1][1], pic[y], sizeof pic[y]);
    hp_over(&home[0][0], 466, 0, 0, all, &w);
    assert(home[120][233] == 0xFFFF && home[400][233] == pic[399][232]);          /* the clock in front; the rest as drawn */
    int g0 = (home[88 - 6][233] >> 5) & 63, g1 = (pic[81][232] >> 5) & 63;
    assert(g0 < g1);                                                             /* darker just above the digits */
    hp_draw(&glass[0][0], 466, 0, 0, all, &g, &w, 233, 233, 256, 0, false);
    for (int y = 6; y < 460; y++) for (int x = 6; x < 460; x++) {
        if ((x - 233) * (x - 233) + (y - 233) * (y - 233) > 228 * 228) continue;
        for (int s = 0; s <= 11; s += 5) {   /* (red and blue; green has a bit more) within one step */
            int m = s == 5 ? 63 : 31, sh = s == 10 ? 11 : s;
            assert(abs(((home[y][x] >> sh) & m) - ((glass[y][x] >> sh) & m)) <= 1);
        }
    }
    for (int y = 0; y < 466; y += 41) {
        hp_rect_t q = { 0, y, 465, y + 40 > 465 ? 465 : y + 40 };
        hp_over(&part[y][0] - 0, 466, 0, y, q, &w);
    }
    hp_draw(&card[0][0], HP_BOX, 0, 0, cb, &g, &w, HP_BOX / 2, HP_BOX / 2, HP_K, 256, true);
    assert(card[m - 113 * HP_K / 256][m] == 0xFFFF);
    /* the zoom from the ready picture: at full size home itself, smaller the same picture as drawn from its parts, in strips too */
    static uint16_t full[466][466];
    hp_draw(&full[0][0], 466, 0, 0, all, &f, &c, 233, 233, 256, 0, false);
    for (int k = 256; k >= HP_K; k -= 41) {
        memset(glass, 0, sizeof glass); memset(part, 0, sizeof part);
        hp_draw(&glass[0][0], 466, 0, 0, all, &f, &c, 233, HP_CY, k, 128, false);
        for (int y = 0; y < 466; y += 29) {
            hp_rect_t q = { 0, y, 465, y + 28 > 465 ? 465 : y + 28 };
            hp_zoom(&part[y][0], 466, 0, y, q, &full[0][0], 233, HP_CY, k, 128);
        }
        int bad = 0;
        for (int y = 0; y < 466; y++) for (int x = 0; x < 466; x++) bad += k == 256 ? part[y][x] != glass[y][x] : lit(part[y][x]) != lit(glass[y][x]);
        assert(bad * 100 < 466 * 466 * 1);          /* (another nearest pixel at an edge) */
    }

    /* the magnet: the row only ever goes with the finger, one to one from 56 px, no step there; a catch starts where it is */
    for (int x = -400; x < 400; x++) assert(hp_magnet(x + 1) > hp_magnet(x) && fabsf(hp_magnet(x + 1) - hp_magnet(x)) < 1.7f);
    assert(hp_magnet(0) == 0 && fabsf(hp_magnet(55.99f) - 56) < 0.05f && hp_magnet(56) == 56 && hp_magnet(-200) == -200);
    assert(hp_magnet(20) < 11 && hp_magnet(-20) > -11);               /* it holds on near the middle */
    for (int p = -340; p <= 340; p += 3) assert(fabsf(hp_magnet(hp_magnet_back(p)) - p) < 0.1f);
    /* let go: past a third of the way, or thrown there; one card at most */
    assert(hp_rest(-100, 0) == 0 && hp_rest(-112, 0) == 1 && hp_rest(112, 0) == -1 && hp_rest(-30, -0.8f) == 1 && hp_rest(-120, 0.5f) == 0 && hp_rest(-300, -9) == 1);
    return 0;
}
"""
FILE_PROG = r"""
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "home_drawing_logic.h"
static uint8_t f[4000000]; static size_t n;
static bool put(void *c, const void *p, size_t k) { (void)c; memcpy(f + n, p, k); n += k; return true; }
static unsigned u16(size_t i) { return f[i] | f[i + 1] << 8; }
static uint16_t px[HD_SIDE][HD_SIDE], pal[256]; static uint8_t ix[HD_SIDE][HD_SIDE];
static size_t frame(size_t at, int one) {   /* as sprites.c reads one: its length, then x0, n and the pixels, a row at a time */
    size_t end = at + 4 + (u16(at) | (size_t)u16(at + 2) << 16);
    at += 4;
    for (int y = 0; y < HD_SIDE; y++) {
        unsigned x0 = u16(at), k = u16(at + 2);
        assert(x0 + k <= HD_SIDE && k > 0);
        const uint8_t *src = one == 1 ? &ix[y][x0] : (uint8_t *)&px[y][x0];
        assert(!memcmp(f + at + 4, src, k * one));
        for (int x = 0; x < HD_SIDE; x++) {      /* nothing the round glass shows is left out */
            double dx = x + 1 - 232.5, dy = y + 1 - 232.5;
            if (dx * dx + dy * dy <= 232.5 * 232.5) assert(x >= (int)x0 && x < (int)(x0 + k));
        }
        at += 4 + k * one;
    }
    assert(at == end);
    return at;
}
int main(void) {
    char s[12]; bool mv;
    hd_name(12, false, s, sizeof s); assert(!strcmp(s, ".d00000012") && hd_id(s, &mv) == 12 && !mv);
    hd_name(99999999, true, s, sizeof s); assert(!strcmp(s, ".m99999999") && hd_id(s, &mv) == 99999999 && mv);
    assert(hd_id("juniper", 0) == -1 && hd_id(".d0000001", 0) == -1 && hd_id(".x00000001", 0) == -1 && hd_id(".d0000001x", 0) == -1 && hd_id(NULL, 0) == -1);
    for (int y = 0; y < HD_SIDE; y++) for (int x = 0; x < HD_SIDE; x++) { px[y][x] = (uint16_t)(x * 7 + y); ix[y][x] = (uint8_t)(x + y); }
    assert(hd_head(put, 0, 1, HD_STILL_MS, NULL) && n == 14 && !memcmp(f, "PSPR\2\0", 6));
    assert(u16(6) == HD_SIDE && u16(8) == HD_SIDE && u16(10) == 1 && u16(12) == HD_STILL_MS);
    assert(hd_frame(put, 0, px, false) && frame(14, 2) == n && n < 2u * HD_SIDE * HD_SIDE * 82 / 100);
    n = 0;
    assert(hd_head(put, 0, 2, 400, pal) && n == 14 + 5 + 512 && f[4] == 3 && f[5] == 1 && u16(14) == HD_SIDE && f[16] == 1 && u16(17) == 256);
    size_t at = n;
    assert(hd_frame(put, 0, ix, true) && hd_frame(put, 0, ix, true) && frame(frame(at, 1), 1) == n);
    return 0;
}
"""
SPRING = r"""
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "gesture_physics.h"
#include "lvgl.h"
#include "home_picker_logic.h"
static uint32_t now; static lv_timer_cb_t step; static bool on; static int at, ended;
uint32_t lv_tick_get(void) { return now; }
lv_timer_t *lv_timer_create(lv_timer_cb_t cb, uint32_t ms, void *u) { (void)ms; (void)u; step = cb; return (lv_timer_t *)&step; }
void lv_timer_resume(lv_timer_t *t) { (void)t; on = true; } void lv_timer_ready(lv_timer_t *t) { (void)t; }
void lv_timer_pause(lv_timer_t *t) { (void)t; on = false; }
static void put(void *o, int32_t v) { (void)o; at = v; }
static void end(void *o) { (void)o; ended = 1; }
static void zoom(int from, int to, float s, int most, int all) {
    int t0 = (int)now, near = 0, lo = from < to ? from : to, hi = from < to ? to : from;
    ended = 0; at = from;
    gp_spring(&at, put, end, from, to, 0, s, ZOOM_D);
    while (!ended) {
        now += 8; step(NULL);
        assert(at >= lo && at <= hi);                    /* no bounce */
        if (!near && abs(at - to) * 10 <= abs(from - to)) near = (int)now - t0;
        assert((int)now - t0 < all);
    }
    assert(near <= most && at == to);
}
int main(void) { zoom(HP_K, 256, GROW_S, 150, 320); return 0; }
"""


def run(prog, *src):
    d = pathlib.Path(tempfile.mkdtemp())
    (d / "t.c").write_text(prog)
    subprocess.run(["cc", "-std=gnu11", "-O1", "-Wall", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I", str(FW), "-o", str(d / "t"),
                    str(d / "t.c"), *[str(FW / x) for x in src], "-lm"], check=True)
    subprocess.run([str(d / "t")], check=True)


class HomePicker(unittest.TestCase):
    def test_hold_let_go_and_the_picture(self):
        run(PROG, "home_picker_logic.c")

    def test_the_zoom_is_there_in_a_tenth_of_a_second(self):
        p = read("home_picker.c")
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "lvgl.h").write_text("#pragma once\n#include <stdint.h>\n#include <stdbool.h>\n#include <stdlib.h>\ntypedef struct lv_timer_t lv_timer_t;\n"
                                  "typedef void (*lv_timer_cb_t)(lv_timer_t *);\nuint32_t lv_tick_get(void);\nlv_timer_t *lv_timer_create(lv_timer_cb_t, uint32_t, void *);\n"
                                  "void lv_timer_ready(lv_timer_t *);void lv_timer_resume(lv_timer_t *);\nvoid lv_timer_pause(lv_timer_t *);\n")
        (d / "t.c").write_text("".join(x + "\n" for x in p.splitlines() if x.startswith(("#define GROW_S", "#define ZOOM_D"))) + SPRING)
        subprocess.run(["cc", "-std=gnu11", "-O1", "-Wall", "-Werror", "-I", str(d), "-I", str(FW), "-o", str(d / "t"), str(d / "t.c"),
                        str(FW / "gesture_physics.c"), "-lm"], check=True)
        subprocess.run([str(d / "t")], check=True)
        self.assertIn("press_force_spring(&s_k, size_exec, shrunk, s_k, HP_K);", p)   # its numbers: test_push_motion
        self.assertIn("gp_spring(&s_dx, slide_exec, landed, (float)s_dx, (float)s_to, v, ROW_S, ROW_D);", p)
        # the zoom copies one ready picture; it goes before the neighbours' are read, and on every way out
        self.assertIn("hp_zoom(px, stride, bx, by, clip, s_full,", p)
        shrunk = p[p.index("static void shrunk(void *o)"):p.index("static void in_place(void)")]
        self.assertLess(shrunk.index("full_free();"), shrunk.index("nav_picker_landed();"))

    def test_one_buzz_a_hold_and_the_pill_hidden_meanwhile(self):
        p, m, u, n = read("home_picker.c"), read("ui_micro.c"), read("ui_status.h"), read("nav.c")
        self.assertNotIn("press_force_pop", p)          # press_force.c alone, once it opened
        self.assertNotIn("ui_micro_hold_click", p)
        card = m[m.index("void ui_micro_hold_card_ready(void)"):m.index("// a held control opened its own mode")]
        self.assertNotIn("haptic_play(", card)          # not the Silent switch's own buzz (29 Dec)
        self.assertIn("HX_SOUND_NONE", m)
        self.assertIn('pop_play("silent.on", s_card_ev, n) : pop_play("pop", HARD, 1)', card)
        # the row's tap reads the same edits the same way, so both give the same events
        row = read("haptic_lab.c")
        for same in ("haptic_hx_edits(", "hx_apply(d, ed, "):
            self.assertIn(same, card)
            self.assertIn(same, row)
        self.assertIn("ui_micro_hold_card_ready();", read("press_force.c"))
        self.assertIn("return haptic_strength() == 0 || cam_quiet_now();", m); self.assertIn("if (ui_micro_pop_quiet()) return false;", m)   # a Click's rules
        bits = [int(x) for x in re.findall(r"#define UI_STATUS_HOLD_\w+\s+(\d+)", u)]
        self.assertEqual(len(bits), len(set(bits)))
        op = p[p.index("bool home_picker_open(void)"):p.index("void home_picker_settled(void)")]
        self.assertGreater(op.index("ui_status_hold(UI_STATUS_HOLD_PICK, true);"), op.index("return false;"))   # no open, nothing hidden
        closed = p[p.index("void home_picker_closed(void)"):p.index("void home_picker_tick(void)")]
        self.assertIn("ui_status_hold(UI_STATUS_HOLD_PICK, false);", closed)   # every way out comes by here (nav.c panel_closed)
        self.assertIn("full_free();", closed)
        # the hold's getting ready is let go when the finger moves or lifts
        self.assertEqual(n.count("            press_force_left();") + n.count("        press_force_left();\n        // how long"), 2)

    def test_only_a_still_finger_on_home_itself_opens_it(self):
        n = read("nav.c")
        self.assertIn('"home_picker.c" "home_picker_logic.c"', read("CMakeLists.txt"))
        self.assertIn("hold_begin(lv_event_get_current_target(e) == s_home);", n)   # not from the mic, Sonos or the badge
        ok = n[n.index("static const char *hold_not(void)"):n.index("static const char *s_hold_not;")]
        for no in ("s_panel", "!nav_home_settled()", "voicechat_bar_home()", "live_busy()", "talk_busy()", "talk_listening()",
                   "watch_active()", "camplay_busy()", "avatar_rest_stage()"):
            self.assertIn(no, ok)
        for said in ("home: a hold of %d ms not looked at: %s", "home: rested %d ms, nothing done"):
            self.assertIn(said, n)        # nothing is refused without a word
        drag = n[n.index("static void drag_cb(lv_event_t *e)"):n.index("void nav_home_drag_attach")]
        self.assertLess(drag.index("// still a tap"), drag.index("press_force_left();"))
        self.assertIn("s_drag = DRAG_IGNORE;                 // not a tap when it lifts", n)

    def test_leaving_keeps_the_face_and_gives_the_memory_back(self):
        p = read("home_picker.c")
        self.assertEqual((p.count("sprites_set_pal_known("), p.count("sprites_set_pal(")), (2, 1))   # a face, a drawing; that drawing once its moving frames are there
        choose = p[p.index("static void choose(void)"):p.index("// ------------------------------------------------------------------ touch")]
        self.assertIn("sprites_set_pal_known(face, l->w, l->h)", choose)
        closed = p[p.index("void home_picker_closed(void)"):p.index("void home_picker_tick(void)")]
        self.assertIn("live_end();", closed)
        self.assertIn("cards_free();", closed)
        n = read("nav.c")
        self.assertIn('{ &s_pick, "Picker"', n)    # an app panel: a talk, the button and going idle close it
        self.assertIn(".landed = home_picker_settled, .leaving = home_picker_pull, .closed = home_picker_closed, ", n)

    def test_home_and_the_card_place_a_face_by_the_same_numbers(self):
        v = read("voicechat_face.c")
        self.assertEqual(v.count(" vc_place("), 1)     # one sum, home's and the picker's
        self.assertEqual(v.count("place_of("), 3)

    def test_a_face_forgotten_is_placed_again(self):
        # 29 Dec: the first check-in after a restart fetched the profiles, the home face forgot its place and the
        # paused tick never found it again: home had no numbers to give the picker, so the hold did nothing
        v = read("voicechat.c")
        self.assertIn("vcface_forget(); home_picker_forget(); s_place_due = true; voicechat_wake(); }", v)
        self.assertIn("(!s_place_due && (!strcmp(pal, s_baked_pal)", v)
        self.assertIn("fp_same(buf, n)", v)

    def test_a_drawing_as_homes_file(self):
        run(FILE_PROG, "home_drawing_logic.c")
        s = read("sprites.c")
        head = s[s.index("static void pal_save(void)"):]
        self.assertIn('nvs_set_str(n, sprites_is_drawing(s_saved_pal) ? "draw" : "pal", s_saved_pal);', head)   # the face stays known
        self.assertIn('nvs_erase_key(n, "draw")', head)                                              # a face chosen: no drawing left
        # a missing one, at the start or later: the last face again
        self.assertIn("if (home_drawing_there(saved) && read_hdr(saved, &hd))", s)
        self.assertIn("sprites_is_drawing(s_pal) && ++gone > 3", s)
        self.assertIn("if (sprites_preview_pal(s_real_face)) continue;", s)
        d = read("home_drawing.c")
        self.assertIn('file_of(name, "idle.part", p, sizeof(p));\n    return clip8_out_open(o, p);', d)   # half a file never has the name
        self.assertIn("strcmp(e->d_name, sprites_pal())", d)       # tidying never takes home's own
        self.assertIn('"home_drawing.c" "home_drawing_logic.c"', read("CMakeLists.txt"))

    def test_a_moving_drawing_plays_in_the_middle(self):
        # 29 Dec
        p, d = read("home_picker.c"), read("home_drawing.c")
        go = p[p.index("static void live_go(lv_timer_t *t)\n{"):p.index("static void live_arm(int ms)\n{")]
        self.assertIn("if (s_st != ST_REST || s_down", go)                       # at rest only
        self.assertIn("else if (s_mv[s_i] == MV_READY) hd_name(s_gid[s_i], true, nm, sizeof(nm));", go)
        self.assertIn("sprites_guest_drawn(nm, s_stage, live_box);", go)         # the faces' own player, home's own blocks
        self.assertNotIn("DRAWINGS) return", go)
        touch = p[p.index("static void touch_cb("):]
        self.assertLess(touch.index("lv_timer_pause(s_live_t);"), touch.index("sprites_guest_freeze(true);"))   # held as a drag starts
        # made at most once, given up at once for a finger, a talk, or a closed picker
        stop = p[p.index("static bool move_stop(void)"):p.index("static void move_look(void)")]
        for w in ("!open_now()", "s_side != DRAWINGS", "s_st != ST_REST", "s_down", "live_busy()", "talk_busy()"):
            self.assertIn(w, stop)
        self.assertIn("if (stop && stop()) { stopped = true; ok = false; break; }", d)
        self.assertIn("if (home_drawing_moves(id, name, n)) return HD_MADE;", d)
        self.assertIn("atomic_exchange(&s_making, true)", d)
        closed = p[p.index("void home_picker_closed(void)"):p.index("void home_picker_tick(void)")]
        self.assertIn("live_end();", closed)                                     # home's blocks back
        self.assertIn("s_mv, MV_ASK", p)                                         # asked again after a new list

    def test_moving_drawings_are_made_ready_behind(self):
        d = read("home_drawing.c")
        self.assertIn("lv_display_get_inactive_time(NULL) > ALONE_MS", d)
        self.assertIn("e->d_name[1] == 'm' && home_drawing_there(e->d_name)", d)   # kept while its drawing is
        self.assertIn("home_drawing_tick();", read("main.c"))
        g = read("gallery.c")
        self.assertIn("home_drawing_due();", g[g.index("void gallery_mark_anim("):g.index("static bool item_anim(")])
        mk = d[d.index("bool home_drawing_make(uint32_t id"):]
        self.assertLess(mk.index("hd_name(id, true"), mk.index("hd_name(id, false"))   # chosen: it moves at once when it's ready

    def test_the_switch_and_the_gallery_side(self):
        p = read("home_picker.c")
        for want in ('i ? "Gallery" : "Faces"', '"Ask Puffs to draw something"', "s_side = id > 0 ? DRAWINGS : FACES;"):
            self.assertIn(want, p)
        L = read("home_picker_logic.h")
        for k, v in (("X", 125), ("Y", 19), ("W", 216), ("H", 48)):
            self.assertRegex(L, rf"#define HP_SW_{k}\s+{v}\b")
        # no drawing's name in a line of the log
        for line in p.splitlines():
            if "use_log(" in line:
                self.assertNotIn("nm", line)
        self.assertIn('snprintf(j->face, sizeof(j->face), "drawing %u"', p)


class CarriedInTheHand(unittest.TestCase):   # 29 Dec
    def test_wired(self):
        m = pathlib.Path(__file__).resolve().parents[2] / "firmware/main"
        n = (m / "nav.c").read_text()
        g = (m / "press_force.c").read_text()
        g = g[g.index("static void look_cb("):]
        g = g[:g.index("\n}\n")]
        self.assertLess(g.index("hp_refuse(s_p0.x, s_p0.y, touch_note_case())"), g.index("give_on();"))   # no buzz, no picture either
        self.assertLess(g.index("k->refused(o, why, no)"), g.index("press_force_start("))
        self.assertLess(g.index("if (h == HP_WAIT)"), g.index("hp_refuse("))           # a tap at the edge stays a tap
        ref = n[n.index("static void home_refused("):n.index("static const press_kind_t HOME_PUSH")]
        self.assertIn("s_hold_no = true;", ref)
        self.assertIn(".no = hold_not, .refused = home_refused", n)
        self.assertIn("s_drag == DRAG_NONE && s_hold_no", n)          # nor a tap as it lifts
        self.assertIn("if (what >= TN_ALMOST) use_log_keep(", (m / "touch_note.c").read_text())

    def test_a_card_with_no_room_is_not_read_for_ever(self):
        h = (pathlib.Path(__file__).resolve().parents[2] / "firmware/main/home_picker.c").read_text()
        self.assertIn("else if (c && !px && c->px) c->clock = vcface_clock_gen();", h)


NEAR_PROG = r"""
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "home_picker_logic.h"
#include "voicechat_logic.h"
#include "face_pal8.h"
#define EXT_RAM_BSS_ATTR
#define ESP_LOGI(...) ((void)0)
#define MALLOC_CAP_SPIRAM 0
#define heap_caps_malloc(n, c) malloc(n)
#define heap_caps_free free
#define storage_ready() true
#define snprintf(p, n, ...) strcpy(p, FILE_AT)
#define FILE_AT "face.bin"
typedef struct __attribute__((packed)) { char magic[4]; uint8_t version, format; uint16_t w, h, frames, loop_ms; } sprite_hdr_t;
static bool hdr_kind_ok(const sprite_hdr_t *h) { return h->version <= 3; }
static size_t read_all_b(int fd, uint8_t *d, size_t n, bool b) { (void)b; ssize_t r = read(fd, d, n); return r < 0 ? 0 : (size_t)r; }
static struct { char pal[24]; int w, h, box[4]; } s_meas_kept;
static uint16_t s_meas_p8[P8_BANDS_MAX * 256 + 234];
typedef struct sprites_rows sprites_rows_t;
MEASURE
ROWS
static uint16_t pic[380 * 456], got[380 * 456], whole[HP_BOX * HP_BOX], card[HP_BOX * HP_BOX], back[HP_BOX * HP_BOX], buf[380 * 456];
static uint8_t file[sizeof card];
static int16_t cut[HP_BOX];
static const hp_rect_t ALL = { 0, 0, HP_BOX - 1, HP_BOX - 1 };
static uint8_t ink[120 * 300];
static void put16(FILE *o, int v) { fputc(v & 255, o); fputc(v >> 8, o); }
static void save(int ver, int w, int h) {   /* three frames, the middle one the still */
    FILE *o = fopen(FILE_AT, "wb");
    sprite_hdr_t hd = { { 'P', 'S', 'P', 'R' }, (uint8_t)ver, ver == 3, (uint16_t)w, (uint16_t)h, 3, 1000 };
    fwrite(&hd, sizeof hd, 1, o);
    if (ver == 3) {
        put16(o, 64); int bands = (h + 63) / 64; fputc(bands, o);
        for (int b = 0; b < bands; b++) { put16(o, 256); for (int i = 0; i < 256; i++) put16(o, 0x4000 + b * 256 + i); }
    }
    for (int f = 0; f < 3; f++) {
        uint32_t len = 0;
        for (int go = 0; go < 2; go++) {
            if (go) fwrite(&len, 4, 1, o);
            for (int y = 0; y < h; y++) {
                int x0 = y < 40 || f != 1 ? 0 : 51 + y % 5, n = y < 40 || f != 1 ? 0 : w - 90 - y % 7;
                if (!go) { len += 4 + n * (ver == 3 ? 1 : 2); continue; }
                put16(o, x0); put16(o, n);
                for (int x = x0; x < x0 + n; x++) {
                    int i = (x * 7 ^ y * 3) & 255, c = 0x4000 + (ver == 3 ? y / 64 : 1) * 256 + i;
                    if (ver == 3) fputc(i, o); else put16(o, c);
                    pic[y * w + x] = (uint16_t)c;
                }
            }
        }
    }
    fclose(o);
}
static bool next(void *r, uint16_t *into, int n) { return sprites_rows_next(r, into, n); }
int main(void) {
    static const int size[2][2] = { { 456, 380 }, { 380, 380 } };
    memset(ink, 255, sizeof ink);
    for (int ver = 2; ver <= 3; ver++) for (int s = 0; s < 2; s++) {
        int w = size[s][0], h = size[s][1], gw, gh, box[4];
        uint32_t tint, r = 0, g = 0, b = 0, k = 0;
        memset(pic, 0, sizeof pic);
        save(ver, w, h);
        /* the rows are the still's, in any pieces; its colour the mean still_look gives */
        sprites_rows_t *f = sprites_rows_open("x", &gw, &gh);
        assert(f && gw == w && gh == h);
        for (int y = 0; y < h; y += 7) assert(sprites_rows_next(f, got + y * w, h - y < 7 ? h - y : 7));
        assert(!sprites_rows_next(f, buf, 1));
        sprites_rows_close(f);
        assert(!memcmp(got, pic, (size_t)w * h * 2));
        for (int y = 0; y < h; y += 2) for (int x = 0; x < w; x += 2) {
            uint16_t c = pic[y * w + x];
            if ((c >> 11) > 3 || ((c >> 5) & 63) > 7 || (c & 31) > 3) { r += (c >> 11) << 3; g += ((c >> 5) & 63) << 2; b += (c & 31) << 3; k++; }
        }
        assert(measure("x", &gw, &gh, box, &tint) && tint == ((r / k) << 16 | (g / k) << 8 | b / k));
        /* the card drawn from pieces is the one drawn from the whole frame, wherever the face stands; a small piece held */
        for (int scale = 90; scale <= 330; scale += 40) for (int top = 90; top <= 200; top += 22) for (int clock = 0; clock < 2; clock++) {
            hp_face_t p = { .px = pic, .w = w, .h = h, .cx = w / 2 + 9, .y0 = 40, .scale = scale, .top = top, .dx = -6 };
            hp_clock_t c = { clock ? ink : NULL, 300, 120, 83, 60, 10, 110, 0xD6D6DC, 0x9E9EA8, NULL };
            memset(whole, 0, sizeof whole); memset(card, 0, sizeof card);
            hp_draw(whole, HP_BOX, 0, 0, ALL, &p, &c, HP_BOX / 2, HP_BOX / 2, HP_K, 256, true);
            int rows = hp_bake_need(&p);
            assert(rows <= h && rows < 70);
            uint16_t *held = malloc((size_t)rows * w * 2);
            f = sprites_rows_open("x", &gw, &gh);
            assert(hp_bake_rows(card, cut, &p, held, rows, next, f));
            sprites_rows_close(f);
            free(held);
            /* to the file and back, read into the end of the card it becomes; then this minute's clock */
            size_t n = hp_pack(card, NULL);
            assert(n <= sizeof card - sizeof(hp_kept_t) && hp_pack(card, file) == n);
            memset(back, 0xAA, sizeof back);
            memcpy((uint8_t *)back + sizeof back - n, file, n);
            assert(hp_unpack(back, (uint8_t *)back + sizeof back - n, n) && !memcmp(back, card, sizeof card));
            assert(!hp_unpack(back, file, n - 2));
            hp_finish(card, cut, false, &c);
            assert(!memcmp(card, whole, sizeof card));
        }
        if (s) {   /* a drawing fills the disc: the largest file there is, and the clock on top with its shadow */
            static uint16_t art[464 * 464]; static uint8_t shade[HP_SHADE_W * HP_SHADE_H], tmp[sizeof shade];
            for (int i = 0; i < 464 * 464; i++) art[i] = (uint16_t)(0x8410 + i % 97);
            hp_face_t p = { .px = art, .w = 464, .h = 464, .cx = 232, .scale = 256, .top = 1, .over = true };
            hp_clock_t c = { ink, 300, 120, 83, 60, 10, 110, 0xD6D6DC, 0x9E9EA8, shade };
            hp_shade_make(&c, shade, tmp);
            memset(whole, 0, sizeof whole); memset(card, 0, sizeof card);
            hp_draw(whole, HP_BOX, 0, 0, ALL, &p, &c, HP_BOX / 2, HP_BOX / 2, HP_K, 256, true);
            hp_draw(card, HP_BOX, 0, 0, ALL, &p, NULL, HP_BOX / 2, HP_BOX / 2, HP_K, 0, true);
            for (int i = 0; i < HP_BOX; i++) cut[i] = HP_NO_CUT;
            size_t n = hp_pack(card, file);
            assert(n > 150000 && n <= sizeof card - sizeof(hp_kept_t));
            memcpy((uint8_t *)back + sizeof back - n, file, n);
            assert(hp_unpack(back, (uint8_t *)back + sizeof back - n, n));
            hp_finish(back, cut, true, &c);
            assert(!memcmp(back, whole, sizeof back));
        }
        truncate(FILE_AT, 60000);   /* cut short: said, not drawn */
        f = sprites_rows_open("x", &gw, &gh);
        assert(!f || !sprites_rows_next(f, got, h));
        sprites_rows_close(f);
    }
    return 0;
}
"""


def part2(s, a, b): return s[s.index(a):s.index(b, s.index(a))]


class RoomForTheNeighbours(unittest.TestCase):
    """31 Dec: a neighbour's face was read whole beside its card and the middle one's, there was no room, and its circle
    stayed empty through the first swipe, then again after it. Its rows are drawn small as they come; the middle's clip waits."""
    def test_a_card_from_a_few_rows_at_a_time(self):
        s = read("sprites.c")
        m = s[s.index("static bool measure(const char *pal, int *w, int *h, int box[4], uint32_t *tint)\n{"):]
        m = m[:m.index("\n}\n") + 3]
        r = s[s.index("struct sprites_rows {"):]
        r = r[:r.index("// n bytes of a file of the switcher's")]
        d = tempfile.mkdtemp()
        prog = NEAR_PROG.replace("MEASURE", m).replace("ROWS", r).replace('FILE_AT "face.bin"', f'FILE_AT "{d}/f"')
        run(prog, "home_picker_logic.c", "voicechat_logic.c")

    def test_wired(self):
        h = read("home_picker.c")
        self.assertNotIn("sprites_load_still(", h)               # never a whole face
        m = h[h.index("static int job_take("):h.index("static uint32_t s_move_id;")]
        self.assertIn("s_st == ST_SHRINK", m)                    # not while home shrinks
        self.assertIn("k == 1 ? s_way : -s_way", m)
        s = h[h.index("static void shrunk(void *o)"):]
        s = s[:s.index("\n}\n")]
        self.assertLess(s.index("full_free();"), s.index("worker_poke();"))
        go = h[h.index("static void live_go(lv_timer_t *t)\n{"):h.index("static void live_arm(int ms)\n{")]
        self.assertLess(go.index("!near_there()"), go.index("hold_still();"))   # the stills, then the middle's own, then its clip
        self.assertLess(go.index("hold_still();"), go.index("sprites_guest_drawn("))
        c = h[h.index("static void cards_make(void)"):h.index("static void worker(void *arg)")]
        self.assertLess(c.index("while (make_one(false))"), c.index("live_arm(1);"))
        self.assertLess(c.index("live_arm(1);"), c.index("while (make_one(true))"))   # what only the next swipe needs comes last


class ReadyWithTheFirstFrame(unittest.TestCase):
    """31 Dec: the neighbours were read only once home had shrunk, 0.4 s for both. Each card's still is kept on the SD card, the
    neighbours' are read while the finger rests, the next ones' while the row does; nothing of it is held once it's over."""
    def test_wired(self):
        h = read("home_picker.c")
        part = lambda a, b: h[h.index(a):h.index(b, h.index(a))]  # noqa: E731
        ready = part("void home_picker_ready(bool on)\n{", "bool home_picker_open(void)\n{")
        self.assertLess(ready.index("full_make();"), ready.index("aim(true);"))     # home's own picture has the room first
        off = ready[:ready.index("full_make();")]
        self.assertIn("s_epoch++;", off)                                            # let go: the read ends, the cards go
        self.assertIn("cards_free();", off)
        op = part("bool home_picker_open(void)\n{", "void home_picker_settled(void)")
        self.assertIn("aim(!s_near);", op)                                          # what the finger's rest read stays
        take = part("static int job_take(", "static bool make_one(bool ahead)")
        self.assertIn("(j->ahead && !still)", take)                                 # ahead: only at rest, no finger
        self.assertIn("was->none && *kept_only", take)                              # never a whole face under a finger
        self.assertIn("j->epoch != s_epoch || s_st == ST_WAIT", h)
        end = part("static void live_end(void)", "static void name_show(int i)")
        self.assertLess(end.index("ahead_free();"), end.index("return;"))           # chosen, pulled, closed
        self.assertIn("ahead_free();", part("static void cards_free(void)", "\n"))
        fits = part("static int kept_open(", "typedef struct { sprites_rows_t *r;")
        for w in ("HP_KEPT_VER", "h->of == frames_bytes(j)", "h->scale == l->scale", "h->top == l->top", "h->dx == l->dx"):
            self.assertIn(w, fits)                                                  # another set, profile or firmware: made again
        self.assertIn("home_drawing_due();", part("void home_picker_forget(void)", "\n"))
        self.assertIn("home_picker_keep(touched);", read("home_drawing.c"))
        self.assertIn('".crd"', part2(read("gallery.c"), "static void leftovers_gone(", "static bool files_gone("))


class StopsNameWhoRan(unittest.TestCase):
    """The stop meter looks from the tick's interrupt on LVGL's own core: from a timer's callback it only ever saw the
    timer task itself ("longest wait: esp_tim 100%")."""
    def test_wired(self):
        u = read("ui_meas.c")
        self.assertIn("esp_register_freertos_tick_hook_for_cpu(look_tick, LVGL_CORE);", u)
        self.assertNotIn("esp_timer_create", u)
        core = int(re.search(r"#define LVGL_CORE (\d)", u).group(1))
        self.assertIn(f".lv_adapter_cfg.task_core_id = {core},", read("main.c"))
        t = u[u.index("static void IRAM_ATTR look_tick(void)"):]
        t = t[:t.index("\n}\n")]
        self.assertLess(t.index("spi_flash_cache_enabled()"), t.index("pcTaskGetName"))


if __name__ == "__main__":
    unittest.main()
