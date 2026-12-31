"""29 Dec: asking for music and tapping its card was very jerky. Music slid in drawn live (23-30 fps on a calm Puffs), Messages
went at once so home showed behind it, and the talk's hang-up (its link closing, a chime, the search) ran in the same half
second. Now Music slides in as one picture over a Messages that stays put, and the hang-up waits for it. The voice message's
fold (6-14 fps in every talk) no longer takes a square root for pixels inside its bubble."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

import sys
sys.path.insert(0, str(Path(__file__).parent))
import lvgl_host as H

FW = H.FW
rd = lambda n: (FW / n).read_text()
NAV, MUSIC = rd("nav.c"), rd("music.c")

STUBS = r'''
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <stdint.h>
#include "lvgl.h"
#include "src/core/lv_obj_private.h"
#include "src/core/lv_obj_draw_private.h"
#include "src/core/lv_obj_event_private.h"
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"
#include "src/misc/lv_event_private.h"
#include "ui_slide.h"
#define MALLOC_CAP_SPIRAM 0
static size_t BIG = 624 * 1024, FREE = 882 * 1024;
size_t heap_caps_get_largest_free_block(uint32_t c) { return BIG; }
size_t heap_caps_get_free_size(uint32_t c) { return FREE; }
static int64_t esp_timer_get_time(void) { return 0; }
static int BUSY, FREED, SLID, BACK, CARDS;
static bool live_busy(void) { return BUSY; }
void watch_warm_free(void) { FREED++; }
static void use_log(const char *f, ...) {}
bool ui_layer_drain(lv_layer_t *l, const char *w) { while (l->draw_task_head) { lv_draw_dispatch_wait_for_request(); lv_draw_dispatch(); } return true; }
static void chat_backdrop(bool o) { BACK++; }
static void camcards_release(bool a) { CARDS++; } static void camcards_closed(void) { CARDS++; }
static void music_slid(void) { SLID++; }
#define SB_PANEL_PIC 16
enum { SHEET_TRAY = 0, SHEET_CHAT = 1 };
static float s_v[2];
static atomic_int s_sheet_busy;
static lv_obj_t *s_music, *s_chat_sheet;
static bool s_ms_chat; static atomic_bool s_ms_on;
static lv_obj_t *s_apps, *s_pick, *s_force; static bool panel_live(const lv_obj_t *o) { return o == s_apps || o == s_pick || o == s_force; }
static ui_slide_t s_pp; static lv_obj_t *s_pp_of; static void panel_pic_end(void);
static const char *panel_name(lv_obj_t *o) { return "x"; }
'''
MAIN = r'''
static uint16_t FB[466 * 466], LIVE[12][466 * 466];
static uint8_t strip[466 * 48 * 2];
static int DREW, CHAT;
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    int w = lv_area_get_width(a);
    for (int y = a->y1; y <= a->y2; y++) memcpy(FB + y * 466 + a->x1, px + (y - a->y1) * w * 2, w * 2);
    lv_display_flush_ready(d);
}
static void drew(lv_event_t *e) { (*(int *)lv_event_get_user_data(e))++; }
static uint32_t T; static uint32_t tick(void) { return T; }
int main(void)
{
    lv_init(); lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(466, 466);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, strip, NULL, sizeof(strip), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush);
    lv_obj_t *home = lv_screen_active();
    lv_obj_t *box[2];
    for (int i = 0; i < 2; i++) {
        lv_obj_t *o = box[i] = lv_obj_create(home);
        lv_obj_remove_style_all(o); lv_obj_set_size(o, 466, 466);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(o, lv_color_hex(i ? 0x402060 : 0x104030), 0);
        lv_obj_set_style_bg_grad_color(o, lv_color_hex(0xC08040), 0);
        lv_obj_set_style_bg_grad_dir(o, LV_GRAD_DIR_VER, 0);
        lv_obj_t *l = lv_label_create(o); lv_label_set_text(l, i ? "Finding your music" : "Messages"); lv_obj_center(l);
        lv_obj_t *arc = lv_arc_create(o); lv_obj_set_size(arc, 440, 440); lv_obj_center(arc);
        lv_obj_add_event_cb(arc, drew, LV_EVENT_DRAW_MAIN, i ? &DREW : &CHAT);
    }
    s_chat_sheet = box[0]; s_music = box[1];
    for (int pass = 0; pass < 2; pass++) {
        lv_obj_set_style_translate_y(s_music, 466, 0);
        lv_obj_remove_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN);
        lv_refr_now(d);
        s_ms_chat = true; BUSY = 1;
        if (pass) music_slide_begin();
        if (pass) printf("bands %d over %d busy %d\n", s_pp.pic.n, s_pp.over != NULL, atomic_load(&s_sheet_busy));
        DREW = CHAT = 0;
        int bad = 0;
        for (int k = 0; k < 12; k++) {
            lv_obj_set_style_translate_y(s_music, k == 11 ? 0 : 420 - k * 38, 0);
            lv_refr_now(d);
            if (!pass) memcpy(LIVE[k], FB, sizeof(FB));
            else for (int i = 0; i < 466 * 466; i++) bad += LIVE[k][i] != FB[i];
        }
        printf("%s: Music's ring drawn %d, differing pixels %d\n", pass ? "picture" : "live", DREW, bad);
        if (pass) {
            printf("chat showing %d\n", !lv_obj_has_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN));
            music_slide_end(); music_slide_end();
            DREW = 0; lv_refr_now(d);
            for (int i = 0; i < 466 * 466; i++) bad += LIVE[11][i] != FB[i];
            printf("after: over %d bands %d busy %d on %d slid %d chat hidden %d real drawn %d bad %d\n", s_pp.over != NULL, s_pp.pic.n,
                   atomic_load(&s_sheet_busy), atomic_load(&s_ms_on), SLID, lv_obj_has_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN), DREW > 0, bad);
        }
    }
    BIG = 40 * 1024; FREE = 300 * 1024;
    music_slide_begin();
    printf("no room: bands %d over %d on %d warm freed %d\n", s_pp.pic.n, s_pp.over != NULL, atomic_load(&s_ms_on), FREED);
    music_slide_end();
    printf("then: on %d slid %d\n", atomic_load(&s_ms_on), SLID);
    BIG = 624 * 1024; FREE = 882 * 1024; BUSY = 0;
    lv_obj_t *app = lv_obj_create(home);   /* the screen goes with its picture still on: nothing is left pointing at it */
    lv_obj_set_size(app, 466, 466); panel_pic_begin(app); s_force = box[1]; panel_pic_begin(box[1]);
    printf("live one: of %d over %d bands %d\n", s_pp_of != NULL, s_pp.over != NULL, s_pp.pic.n);
    panel_pic_begin(app); lv_obj_delete(app); panel_pic_end();
    printf("deleted: over %d bands %d busy %d\n", s_pp.over != NULL, s_pp.pic.n, atomic_load(&s_sheet_busy));
    return 0;
}
'''


@unittest.skipUnless(H.available(), "needs LVGL's source")
class Slide(unittest.TestCase):
    def test_same_pixels_and_hardly_any_of_music_drawn(self):
        fns = [H.func(NAV, h) for h in ("static void panel_pic_begin(lv_obj_t *o)\n", "static void panel_pic_end(void)\n", "static void ms_chat_away(void)   //",
                                        "static void music_slide_begin(void)   //", "static void music_slide_end(void)     //")]
        lib = re.sub(r'#include "(?:esp_heap_caps|ui_drain|watch)\.h"\n', "", rd("ui_slide.c"))
        out = H.run(STUBS + lib + "\n".join(fns) + MAIN, FW / "ui_shot.c")
        self.assertIn("bands 1 over 1 busy 16", out)
        live = int(re.search(r"live: Music's ring drawn (\d+)", out)[1])
        self.assertGreater(live, 12)
        pic = re.search(r"picture: Music's ring drawn (\d+), differing pixels 0\n", out)
        self.assertTrue(pic, out)
        self.assertLess(int(pic[1]), live / 5)   # (only in a strip with both Messages and Music in it)
        self.assertIn("chat showing 1", out)
        self.assertIn("after: over 0 bands 0 busy 0 on 0 slid 1 chat hidden 1 real drawn 1 bad 0", out)
        self.assertIn("no room: bands 0 over 0 on 1 warm freed 1", out)
        self.assertIn("then: on 0 slid 2", out)
        self.assertIn("live one: of 0 over 0 bands 0", out)
        self.assertIn("deleted: over 0 bands 0 busy 0", out)


class Order(unittest.TestCase):
    def f(self, src, head): return H.func(src, head)

    def test_every_app_goes_as_a_picture(self):   # 29 Dec
        g = self.f(NAV, "static void go(lv_obj_t *target")
        self.assertLess(g.index("else panel_pic_begin(target);"), g.index("panel_slide(target, 0, false);"))
        lv = self.f(NAV, "static void panel_leave(int32_t to)")
        self.assertLess(lv.index("panel_pic_begin(p);"), lv.index("pal_uncover();"))     # its room before home's frames come back
        self.assertLess(lv.index("pal_uncover();"), lv.index("panel_slide(p, to, true);"))
        self.assertIn("panel_pic_begin(s_pd.panel);", self.f(NAV, "static void pull_down_tick(lv_timer_t *t)\n"))
        self.assertIn("panel_pic_begin(s_music);", self.f(NAV, "static void music_pull_home("))
        for h in ("static void panel_opened(lv_anim_t *a)", "static void panel_closed(lv_anim_t *a)", "static void music_panel_tick(void)"):
            self.assertIn("panel_pic_end();", self.f(NAV, h), h)                           # never left as a picture
        self.assertIn("if (closing) gp_spring_leaves(o);", self.f(NAV, "static void panel_slide("))
        # the ones that stay live, each with its reason; a new one is a decision, not an accident
        table = NAV[NAV.index("static const app_panel_t APPS[] = {"):]
        self.assertEqual(re.findall(r"^    \{ &(s_\w+), .*\.live = true \},   // \(\S", table[:table.index("};")], re.M), ["s_pick", "s_force"])
        self.assertEqual(NAV.count(".live = "), 2)
        self.assertIn("return a ? a->live : o == s_apps;", self.f(NAV, "static bool panel_live(const lv_obj_t *o)"))
        self.assertIn("if (panel_live(o)) return;", self.f(NAV, "static void panel_pic_begin(lv_obj_t *o)\n{"))

    def test_nothing_slides_a_panel_around_it(self):   # who moves a whole panel up or down: all of them here
        moves = [m for m in re.findall(r"(?:lv_obj_set_style_translate_y|gp_spring)\((\w+|s_pd\.panel), ", NAV)]
        whole = {"s_music", "s_panel", "s_settings", "s_hlab", "s_cams", "s_guide", "s_pals", "s_notes", "s_gallery", "s_force", "s_pd.panel", "target", "o"}
        seen = sorted(m for m in moves if m in whole and m != "o")
        self.assertEqual(seen, sorted(["s_music", "s_panel", "s_panel", "s_pd.panel", "s_hlab", "target"]))
        for n in ("ui_slide_take(", "ui_shot_take("):
            who = {f.name for f in FW.glob("*.c") if n in f.read_text()} - {"ui_slide.c", "ui_shot.c", "ui_grow.c", "now_scroll.c"}   # (one row each, not a page)
            self.assertEqual(who, {"nav.c", "speaker_tiles.c"} if n == "ui_slide_take(" else {"nav.c"}, n)   # the speakers' sheet: over Music, its own picture

    def test_messages_both_ways(self):
        t = self.f(NAV, "static void open_shot_take(void)     //")
        self.assertIn("const bool closing = s_v[SHEET_CHAT] >= 1.0f;", t)
        self.assertIn("open_shot_make(bands, closing);", t)
        t = self.f(NAV, "static void open_shot_make(int bands, bool closing)\n{")
        self.assertIn("if (closing) lv_obj_set_style_translate_y(s_chat_sheet, 466, 0);", t)
        self.assertIn("(open ? s_v[which] <= 0 : s_v[which] >= 1.0f)", self.f(NAV, "static void settle_v("))
        p = self.f(NAV, "static void pull_down_tick(lv_timer_t *t)\n")
        self.assertLess(p.index("open_shot_take();"), p.index("apply_sheet(SHEET_CHAT, 1.0f - "))

    def test_every_way_out_ends_it(self):
        for h in ("static void panel_opened(lv_anim_t *a)", "static void panel_closed(lv_anim_t *a)", "static void panel_leave(int32_t to)",
                  "static void go(lv_obj_t *target", "static void music_pull_home(", "void nav_music_sheet(", "static void music_panel_tick(void)"):
            self.assertIn("music_slide_end();", self.f(NAV, h), h)
        # opening Music never ends its own slide's stay of Messages
        self.assertIn("if (s_music && s_panel == s_music) music_slide_end();", self.f(NAV, "static void go(lv_obj_t *target"))

    def test_picture_before_the_clock(self):
        g = self.f(NAV, "static void go(lv_obj_t *target")
        self.assertLess(g.index("lv_obj_remove_flag(target, LV_OBJ_FLAG_HIDDEN);"), g.index("music_slide_begin();"))
        self.assertLess(g.index("music_slide_begin();"), g.index("panel_slide(target, 0, false);"))

    def test_hang_up_waits_for_the_slide(self):
        a = self.f(MUSIC, "void music_ask_open(")
        self.assertNotIn("live_stop", a)
        self.assertIn("live_hush();", a)                                   # silent at once
        self.assertLess(a.index("s_pend.on = true;"), a.index("nav_open_music_locked();"))   # the picture shows the request
        self.assertIn("if (!nav_music_sliding()) music_slid();", a)        # never left talking
        self.assertIn('live_stop_by("Go to music");', self.f(MUSIC, "void music_slid(void)"))
        c = rd("live_chat.c")
        self.assertLess(c.index("else if (nav_music_sliding()) {}"), c.index('live_stop_by("Messages put away")'))
        self.assertIn("music_moving() || nav_music_sliding()", self.f(MUSIC, "void music_tick(void)"))


OLD = r'''
static void old_capsule(uint16_t *rgb, uint8_t *a, int w, int h, float x0, float y0, float x1, float y1, float r, uint16_t col, float alpha)
{
    if (alpha <= 0) return;
    int xa = (int)floorf(fminf(x0, x1) - r - 1), xb = (int)ceilf(fmaxf(x0, x1) + r + 1);
    int ya = (int)floorf(fminf(y0, y1) - r - 1), yb = (int)ceilf(fmaxf(y0, y1) + r + 1);
    if (xa < 0) xa = 0; if (ya < 0) ya = 0; if (xb > w - 1) xb = w - 1; if (yb > h - 1) yb = h - 1;
    float dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy, sr, sg, sb;
    rgb_split(col, &sr, &sg, &sb);
    for (int y = ya; y <= yb; y++) for (int x = xa; x <= xb; x++) {
        float px = x + 0.5f, py = y + 0.5f, t = len2 > 0 ? ((px - x0) * dx + (py - y0) * dy) / len2 : 0;
        t = clampf(t, 0, 1);
        float qx = px - (x0 + t * dx), qy = py - (y0 + t * dy), cov = r + 0.5f - sqrtf(qx * qx + qy * qy);
        if (cov <= 0) continue;
        float sa = (cov > 1 ? 1 : cov) * alpha, dr, dg, db;
        size_t k = (size_t)y * w + x;
        rgb_split(rgb[k], &dr, &dg, &db);
        if (!a) { rgb[k] = rgb_join(sr * sa + dr * (1 - sa), sg * sa + dg * (1 - sa), sb * sa + db * (1 - sa)); continue; }
        float da = a[k] / 255.0f, oa = sa + da * (1 - sa);
        if (oa <= 0) continue;
        float kd = da * (1 - sa) / oa, ks = sa / oa;
        rgb[k] = rgb_join(sr * ks + dr * kd, sg * ks + dg * kd, sb * ks + db * kd);
        a[k] = (uint8_t)(oa * 255.0f + 0.5f);
    }
}
#include <stdio.h>
#include <stdlib.h>
#define W 252
#define HH 52
static uint16_t A[2][W * HH]; static uint8_t AA[2][W * HH];
typedef void (*cap_t)(uint16_t *, uint8_t *, int, int, float, float, float, float, float, uint16_t, float);
static void frame(cap_t f, int i, float e, const uint8_t *lv, int opaque)
{
    vc_fold_t v; vc_fold_at(e, 330, 300, &v);
    memset(A[i], 0, sizeof(A[i])); memset(AA[i], 0, sizeof(AA[i]));
    uint8_t *a = opaque ? NULL : AA[i];
    float r = v.box_h / 2, half = v.box_w / 2 - r, x = W / 2.0f - (VC_WAVE_PILLS - 1) * v.pitch / 2, pr = v.pill_w / 2;
    f(A[i], a, W, HH, W / 2.0f - half, HH / 2.0f, W / 2.0f + half, HH / 2.0f, r, 0x1C9F, v.box_a);
    for (int k = 0; k < VC_WAVE_PILLS; k++, x += v.pitch) {
        float h = vc_pill_h(lv[k] / 255.0f, v.pill_w, v.maxh) / 2 - pr;
        f(A[i], a, W, HH, x, HH / 2.0f - h, x, HH / 2.0f + h, pr, 0xFFFF, 1.0f);
    }
    f(A[i], a, W, HH, 20, 10, 60, 40, 5, 0xF800, 0.5f);   // a slanted one, half through
}
int main(void)
{
    uint8_t lv[VC_WAVE_PILLS];
    for (int k = 0; k < VC_WAVE_PILLS; k++) lv[k] = (uint8_t)(k * 53);
    int off = 0, worst = 0;
    for (int o = 0; o < 2; o++) for (int s = 0; s <= 40; s++) {
        frame(old_capsule, 0, s / 40.0f, lv, o); frame(vc_capsule, 1, s / 40.0f, lv, o);
        for (int i = 0; i < W * HH; i++) {
            int d[4] = { (A[0][i] >> 11) - (A[1][i] >> 11), ((A[0][i] >> 5) & 63) - ((A[1][i] >> 5) & 63), (A[0][i] & 31) - (A[1][i] & 31), AA[0][i] - AA[1][i] };
            for (int j = 0; j < 4; j++) { int m = abs(d[j]); if (m) off++; if (m > worst) worst = m; }
        }
    }
    long n[2];
    for (int i = 0; i < 2; i++) {
        ROOTS = 0;
        for (int s = 0; s <= 20; s++) frame(i ? vc_capsule : old_capsule, i, s / 20.0f, lv, 0);
        n[i] = ROOTS;
    }
    printf("off %d worst %d roots %ld of %ld\n", off, worst, n[1], n[0]);
}
'''


class Fold(unittest.TestCase):
    def test_same_picture_fewer_roots(self):
        with tempfile.TemporaryDirectory() as t:
            (Path(t) / "t.c").write_text('#include <math.h>\nstatic long ROOTS;\nstatic float root(float v) { ROOTS++; return sqrtf(v); }\n#define sqrtf root\n#include "%s"\n' % (FW / "voicechat_logic.c") + OLD)
            subprocess.run(["cc", "-O2", "-w", "-I", str(FW), t + "/t.c", "-lm", "-o", t + "/t"], check=True)
            out = subprocess.run([t + "/t"], check=True, capture_output=True, text=True).stdout
        worst, new, old = map(int, re.match(r"off \d+ worst (\d+) roots (\d+) of (\d+)", out).groups())
        self.assertLessEqual(worst, 1, out)
        self.assertLess(new, old * 0.3, out)   # (counted, not timed: the Mac's own speed says nothing about Puffs')


if __name__ == "__main__":
    unittest.main()
