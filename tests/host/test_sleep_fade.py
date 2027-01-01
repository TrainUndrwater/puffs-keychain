"""The way into the sleep clock (30 Dec): one second's fade instead of a cut. rest_fade.h is compiled and run, main.c's own
sequence is run against a pretend panel and clock, and avatar.c's cover is drawn by the real LVGL."""
import re
import unittest

import lvgl_host
from test_rest_screen import AV, FACE, FW, MAIN, RUN, body, cc

LOGIC = r"""
#include <stdio.h>
#include "rest_fade.h"
int main(void)
{
    for (int i = 0; i <= 100; i++) {
        const float t = i / 100.f;
        rest_fade_t h = rest_fade_at(t), b = rest_fade_back(rest_fade_at(.6f), t);
        printf("%d %d %d %d %d %d\n", h.face, h.alone, rest_fade_level(true, 178, 17, t), rest_fade_level(false, 178, 17, t), b.face, b.alone);
    }
    // two pixels at once give what one at a time gives, wherever they start
    int bad = 0;
    uint16_t in[9], out[10];
    for (int i = 0; i < 65536; i += 9) for (int k = 0; k <= 32; k += 1 + i % 3) {
        for (int j = 0; j < 9; j++) in[j] = i + j * 7001;
        for (int off = 0; off < 2; off++) for (int from = 0; from < 2; from++) {
            rest_fade_copy(out + off, in + from, 8, k);
            for (int j = 0; j < 8; j++) {
                const int c = in[j + from], m = 32 - k;
                bad += out[off + j] != (uint16_t)((c >> 11) * m / 32 << 11 | (c >> 5 & 63) * m / 32 << 5 | (c & 31) * m / 32);
            }
        }
        // what comes through never runs over into the next colour, and ends as the clock on black
        for (int a = 0; a < 256; a += 51) {
            uint16_t p; rest_fade_copy(&p, &in[0], 1, k);
            const int q = rest_fade_through(p, in[1], a, k), r = (p >> 11) + ((in[1] >> 11) * a * k + 4080) / 8160, g = (p >> 5 & 63) + ((in[1] >> 5 & 63) * a * k + 4080) / 8160;
            bad += r > 31 || g > 63 || q >> 11 != r || (q >> 5 & 63) != g || (k == 32 && a == 255 && q != in[1]) || (k == 0 && q != in[0]);
        }
    }
    printf("%d\n", bad);
}
"""


class Curves(unittest.TestCase):
    def test_all(self):
        *rows, bad = cc("#include <stdlib.h>\n" + LOGIC)().splitlines()
        rows = [list(map(int, r.split())) for r in rows]
        col = lambda i: [r[i] for r in rows]  # noqa: E731
        self.assertEqual((rows[0], rows[100]), ([0, 0, 178, 178, rows[60][0], 0], [32, 1, 17, 17, 0, 0]))
        for i, up in ((0, 1), (1, 1), (2, -1), (4, -1)):
            self.assertTrue(all((b - a) * up >= 0 for a, b in zip(col(i), col(i)[1:])), i)
        self.assertEqual((rows[19][1], rows[20][1], rows[85][0], rows[70][0] < 32), (0, 1, 32, True))
        app = col(3)                                                      # an app: down to 0, up again on home's clock
        self.assertEqual((set(app[45:51]), sorted(app[:46], reverse=True), sorted(app[50:])), ({0}, app[:46], app[50:]))
        lum = [r[2] ** (1 / 2.2) for r in rows]                           # even for the eye: the middle is the middle
        self.assertAlmostEqual(lum[50], (lum[0] + lum[100]) / 2, delta=.1)
        self.assertEqual(bad, "0")


STEPS = RUN[:RUN.index("int main(int c, char **v)")] + r"""
static int slow;
static void loop(void)
{
    for (int k = 0; slow && k < 2; k++) {   // 40 ms drawing, a strip each 10, then 10 ms of timers
        for (int i = 0; i < 4; i++) { T += 10; inactive += 10; if (strip) strip(0); }
        turn(10);
    }
    if (!slow) turn(100);
    screen_maybe_sleep(false); rest_tick();
}
int main(int c, char **v)
{
    const char *how = v[1]; const int at = atoi(v[2]);
    s_last_activity = T; s_on_battery = true; in_app = !strcmp(how, "app"); inactive = 0;
    slow = !strcmp(how, "slow"); chat = !strcmp(how, "chat"); if (chat) in_app = 1;
    while (!fades) loop();
    const int64_t t0 = T;
    int homes = home, lo = 999, shown_after = 0;
    while (T - t0 < at) { loop(); if (s_screen == SCREEN_AWAKE && panel < lo) lo = panel; if (in_app && home > homes && s_screen == SCREEN_AWAKE && stage != 1) printf("SEEN "); if (stage == 1 && !drawn && level && s_screen == SCREEN_AWAKE) printf("EARLY "); if (T - t0 > shown_after + 600) drawn = stage == 1; }
    printf(" %d %d %d %d %d | ", s_screen, panel, pic.face, stage, home - homes);
    if (!strcmp(v[3], "touch")) { inactive = 0; turn(10); printf("%d ", tcb == ramp_cb); turn(90); if (inactive < 400) screen_wake(); screen_maybe_sleep(false); }
    if (!strcmp(v[3], "button")) screen_wake();
    if (!strcmp(v[3], "busy")) { turn(100); screen_maybe_sleep(true); }
    if (!strcmp(v[3], "slider")) printf("%d ", slider);
    for (int i = 0; i < 5; i++) loop();
    printf("%d %d %d %d %d", s_screen, panel, pic.face, pic.alone, stage);
}
"""


class Sequence(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        run = cc(STEPS)
        cls.go = staticmethod(lambda how, at, then="": [x.split() for x in run(how, at, then).replace("[", " [").split("|")])

    def strip(self, words):
        return [int(w) for w in words if w.lstrip("-").isdigit()]

    def test_it_ends_on_the_level_that_is_set(self):
        a, b = self.go("home", 1300)
        self.assertEqual(self.strip(a)[-5:], [1, 15, 0, 1, 1])             # the time, 15 % by day, the cover whole, home once
        self.assertEqual(self.strip(b), [1, 15, 0, 0, 1])

    def test_awake_till_it_is_over(self):                                 # light sleep, Wi-Fi and the held face go by it
        a, _ = self.go("home", 700)
        s, panel, face, stage, _ = self.strip(a)[-5:]
        self.assertEqual((s, stage), (0, 0))
        self.assertTrue(15 <= panel < 70 and 0 < face <= 32)

    def test_a_touch_at_any_point_brightens_from_there(self):
        for at in range(100, 1000, 100):
            for how, then in [(h, t) for h in ("home", "app") for t in ("touch", "button", "busy")]:
                _, b = self.go(how, at, then)
                got = self.strip(b)
                if then == "touch":
                    self.assertEqual(got.pop(0), 1, at)                   # at once, on LVGL's own task
                self.assertEqual(got[-5:], [0, 70, 0, 0, 0], (at, how, then))   # (after the line, if it got that far)

    def test_an_app_goes_dark_first_and_home_is_put_back_unseen(self):
        a, _ = self.go("app", 1500)
        self.assertNotIn("SEEN", a)                                       # only under home's clock
        self.assertNotIn("EARLY", a)                                      # the panel stays at 0 till that clock is on it
        self.assertEqual(self.strip(a)[-5:], [1, 15, 0, 1, 1])

    def test_an_open_chat_stays(self):
        a, _ = self.go("chat", 1500)
        self.assertEqual(self.strip(a)[-5:], [1, 15, 0, 1, 0])

    def test_a_step_is_one_command_and_the_line_counts_both(self):
        a, _ = self.go("home", 1300)
        line = " ".join(a)
        steps, longest = map(int, re.search(r"sleep fade: (\d+) brightness steps, longest (\d+) ms; 15 pictures, draw 9 ms each", line).groups())
        self.assertGreaterEqual(steps, 60)
        a, _ = self.go("slow", 1300)                                      # each picture holds the timer up for 40 ms: a step between its strips
        slow, longest2 = map(int, re.search(r"sleep fade: (\d+) brightness steps, longest (\d+) ms", " ".join(a)).groups())
        self.assertGreater(slow, 45)
        self.assertLessEqual(longest2, 20)
        self.assertEqual(self.strip(a)[-5:], [1, 15, 0, 1, 1])
        self.assertLessEqual(longest, 20)

    def test_the_slider_keeps_its_own_value(self):
        f = MAIN[MAIN.index("static void fade_drop(void)"):MAIN.index("static void screen_off(const char *why)   // black now")]
        self.assertNotIn("nvs", f)
        self.assertNotIn("nav_bright_", f)
        _, b = self.go("home", 1300, "slider")
        self.assertEqual(self.strip(b)[0], 70)


# Home itself: voicechat_face.c whole, with its real digits, and avatar.c's rest, on the real LVGL. A face of 360 x 330 that moves,
# its head over the clock's foot; a glass button and the strip on the top layer, a badge on home's screen, home's touch area over all.
SCENE = r"""
#include "lvgl.h"
#include "src/core/lv_obj_private.h"
#include "src/draw/lv_draw_private.h"
#include "src/display/lv_display_private.h"
#include "src/misc/lv_area_private.h"
#include "font/lv_font_fmt_txt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "voicechat_face.h"
#include "voicechat_logic.h"
#include "rest_logic.h"
#include "rest_fade.h"
#define EXT_RAM_BSS_ATTR
#define ESP_LOGI(...)
#define ESP_LOGW(...)
#define MALLOC_CAP_SPIRAM 0
#define heap_caps_malloc(n, c) malloc(n)
#define strlcpy(d, s, n) snprintf(d, n, "%s", s)
static uint32_t ms = 1000; static uint32_t tick(void) { return ms; }
static int64_t esp_timer_get_time(void) { return ms * 1000LL; }
static int minute = 48; static time_t clk(time_t *t) { return 1798632000 / 3600 * 3600 + minute * 60; }
#define time clk
static bool wallclock_valid(void) { return true; }
static void use_log(const char *f, ...) {}
static bool camplay_busy(void) { return false; } static bool cam_alert_showing(void) { return false; } static bool nav_music_open(void) { return false; }
static bool nav_chat_open(void) { return false; } static bool nav_panel_open(void) { return false; } static bool nav_tray_open(void) { return false; } static bool nav_on_home(void) { return true; }
static void sprites_hold(int b, bool on) {} static bool sprites_active(void) { return true; }
static lv_obj_t *s_scr, *s_mirror; static void sprites_set_mirror(lv_obj_t *o) { s_mirror = o; }
static lv_obj_t *s_sprite; static lv_obj_t *avatar_sprite_obj(void) { return s_sprite; } static void avatar_vcface(bool on) {}
static bool ui_layer_drain(lv_layer_t *l, const char *w) { while (l->draw_task_head) { lv_draw_dispatch_wait_for_request(); lv_draw_dispatch(); } return true; }
int avatar_rest_stage(void);
void avatar_rest(int stage);
@AV@
@FACE@
static uint16_t glass[466 * 466];
static int sent;
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p)
{
    const int w = a->x2 - a->x1 + 1;
    for (int y = a->y1; y <= a->y2; y++) { memcpy(&glass[y * 466 + a->x1], p, w * 2); p += w * 2; }
    sent += w * (a->y2 - a->y1 + 1);
    lv_display_flush_ready(d);
}
static void round2(lv_event_t *e) { lv_area_t *a = lv_event_get_param(e); a->x1 &= ~1; a->y1 &= ~1; a->x2 |= 1; a->y2 |= 1; }
static lv_obj_t *at(lv_obj_t *p, int x, int y, int w, int h, uint32_t c)
{
    lv_obj_t *o = lv_obj_create(p); lv_obj_remove_style_all(o); lv_obj_set_pos(o, x, y); lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, 30, 0); lv_obj_set_style_bg_color(o, lv_color_hex(c), 0); lv_obj_set_style_bg_opa(o, 200, 0); return o;
}
static uint16_t *px[2]; static lv_image_dsc_t fr[2]; static int W = 360, H = 330, nfr;
static FILE *art;
static void paint(int k)   // a face of the file's, else a round head that sways
{
    uint16_t *p = px[k & 1];
    if (art) { if (fread(p, 2, W * H, art) == W * H) return; fseek(art, 4, SEEK_SET); fread(p, 2, W * H, art); return; }
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        const int dx = x - W / 2 - k % 5, dy = y - H / 2, in = dx * dx * 4 + dy * dy * 5 < H * H;
        p[y * W + x] = in ? (uint16_t)((20 + x % 11) << 11 | (30 + y % 31) << 5 | (x + y) % 31) : 0;
    }
}
static void frame(void)   // the player's: a buffer filled, then handed over (sprites.c show_slot)
{
    const int k = nfr++;
    paint(k);
    lv_image_set_src(s_mirror, &fr[k & 1]);
    FRAME_IN;
}
static int differ(const uint16_t *a, const uint16_t *b)   // the most any colour of any pixel is off
{
    int most = 0;
    for (int i = 0; i < 466 * 466; i++) {
        const int r = abs((a[i] >> 11) - (b[i] >> 11)), g = abs((a[i] >> 5 & 63) - (b[i] >> 5 & 63)), l = abs((a[i] & 31) - (b[i] & 31));
        if (r > most) most = r; if (g > most) most = g; if (l > most) most = l;
    }
    return most;
}
static void keep(const char *dir, int pct)
{
    char f[300]; snprintf(f, sizeof(f), "%s/%d.raw", dir, pct);
    FILE *o = fopen(f, "wb"); if (o) { fwrite(glass, 2, 466 * 466, o); fclose(o); }
}
static int lit_free(void)   // the clock's brightest digit pixels the face never reaches, altogether
{
    int n = 0; for (int y = 40; y < 130; y++) for (int x = 60; x < 406; x++) n += glass[y * 466 + x] >> 11; return n;
}
int main(int c, char **v)   // how (play, still, scaled, drawing, minute, stop), a directory for pictures, a face's frames
{
    static uint8_t buf[466 * 50 * 2]; static uint16_t was[466 * 466], end[466 * 466];
    const char *how = v[1], *dir = c > 2 ? v[2] : "";
    if (c > 3 && (art = fopen(v[3], "rb"))) { uint16_t wh[2]; fread(wh, 2, 2, art); W = wh[0]; H = wh[1]; }
    const bool over = !strcmp(how, "drawing"), play = strcmp(how, "still") && !over;
    if (over) W = H = 464;
    lv_init(); lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(466, 466);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_flush_cb(d, flush);
    lv_display_set_buffers(d, buf, NULL, sizeof(buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_add_event_cb(d, round2, LV_EVENT_INVALIDATE_AREA, NULL);
    s_scr = lv_screen_active();
    lv_obj_set_style_bg_color(s_scr, lv_color_black(), 0); lv_obj_set_style_bg_opa(s_scr, 255, 0);
    s_sprite = lv_image_create(s_scr); lv_obj_add_flag(s_sprite, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < 2; i++) { px[i] = calloc(W * H, 2); fr[i] = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = W, .h = H, .stride = W * 2 }, .data_size = W * H * 2, .data = (void *)px[i] }; }
    at(s_scr, 40, 300, 70, 34, 0x30D158);                                            // the badge
    lv_obj_t *touch = lv_obj_create(s_scr); lv_obj_remove_style_all(touch); lv_obj_set_size(touch, 466, 466);
    at(touch, 380, 290, 40, 40, 0xFF9F0A);
    at(lv_layer_top(), 60, 370, 72, 72, 0xFFFFFF); at(lv_layer_top(), 334, 370, 72, 72, 0xFFFFFF); at(lv_layer_top(), 193, 8, 80, 22, 0x8E8E93);
    vcface_tick(0, false);
    paint(0); nfr = 0;
    int box[4]; uint32_t pal;
    if (over) { vcf_look_t l; vcface_drawing_look(&l, "d"); vcface_set_look(&l); }
    else { still_look(px[0], W, H, box, &pal); vcface_place("x", W, H, box, !strcmp(how, "scaled") ? "scale=80" : NULL); vcface_bake(px[0], W, H); }
    if (!strcmp(how, "scaled")) { s_scale = 200; pal_apply(); }
    frame();
    for (int i = 0; i < 20; i++) { ms += 20; lv_timer_handler(); }
    lv_obj_invalidate(s_scr); lv_refr_now(d);
    memcpy(was, glass, sizeof(was));
    const int digits = lit_free();
    int most = 0, pics = 0, moved = 0, next = 30;
    long all = 0;
    for (int t = 0; t <= 1000; t += 10) {
        ms += 10;
        if (play && t >= next) { next += 66; frame(); }
        if (!strcmp(how, "minute") && t == 500) { minute++; lv_timer_ready(s_clock_t); }
        if (!strcmp(how, "stop") && t == 600) break;
        STEP(t);
        sent = 0; lv_timer_handler(); lv_refr_now(d);
        if (sent) { pics++; all += sent; if (sent > most) most = sent; }
        if (abs(lit_free() - digits) > 0) moved++;
        if (*dir && t % 250 == 0) keep(dir, t / 10);
    }
    printf("%d %d %d %d ", most, pics, pics ? (int)(all / pics) : 0, moved);
    if (!strcmp(how, "stop")) {
        for (int t = 0; t <= 200; t += 10) { ms += 10; BACK(t); lv_timer_handler(); lv_refr_now(d); }
        lv_image_set_src(s_mirror, &fr[0]); paint(0); lv_refr_now(d);
        printf("%d", differ(was, glass));
        return 0;
    }
    memcpy(end, glass, sizeof(end));
    avatar_rest(1); lv_refr_now(d);                                                   // what the rest puts there: its own picture, whole
    printf("%d %d", differ(end, glass), lit_free());
    if (*dir) keep(dir, 101);
}
"""
NEW = """#define FRAME_IN vcface_frame_in()
#define STEP(t) avatar_rest_fade(rest_fade_at(t / 1000.f))
#define BACK(t) avatar_rest_fade(rest_fade_back(rest_fade_at(.6f), t / 200.f))
"""


def scene(av, face, macros=NEW):
    a = av[av.index("static bool s_covered;"):]
    a = a[:a.index("\n}\n", a.index("void avatar_rest(int stage)")) + 3]
    f = re.sub(r'#include [<"].*\n', "", face)
    return macros + SCENE.replace("@AV@", a).replace("@FACE@", f)


EXTRA = [FW / "voicechat_logic.c", FW / "home_picker_logic.c", FW / "oswald_180_clock.c"]


@unittest.skipUnless(lvgl_host.available(), "no LVGL here")
class Drawn(unittest.TestCase):
    def go(self, how):
        return list(map(int, lvgl_host.run(scene(AV, FACE), *EXTRA, args=(how,)).split()))

    def test_no_step_draws_the_whole_screen_and_the_clock_stays(self):
        for how in ("play", "still", "scaled", "stop", "drawing"):
            most, pics, each, moved, end, *_ = self.go(how)
            with self.subTest(how=how):
                if how != "drawing":                                       # (that one fills the glass itself: once a picture, nothing over it)
                    self.assertLess(most, 466 * 466)
                    self.assertEqual(moved, 0)                             # the clock's digits
                self.assertLessEqual(pics, 18)                             # the face's own frames, and the one the buttons go in
                self.assertLessEqual(end, 2 if how == "drawing" else 1)    # the end is the rest's own picture (rounding); stopped, home as it was
            if how == "play":
                self.assertLess(each, 466 * 466 * 2 // 3)

    def test_the_minute_changes_on_the_way(self):
        _, _, _, moved, end, _ = self.go("minute")
        self.assertGreater(moved, 0)
        self.assertLessEqual(end, 1)


class Wired(unittest.TestCase):
    def test_nothing_lies_over_it_and_no_picture_is_kept(self):
        b = AV[AV.index("static bool s_alone;"):AV.index("static void rest_make(void)")] + FACE[FACE.index("static int s_dim, s_dim_to;"):FACE.index("static void clock_draw_cb(")]
        for w in ("malloc", "snapshot", "draw_buf_create", "s_rest,", "lv_obj_invalidate(s_scr)", "lv_obj_invalidate(lv_layer_top())"):
            self.assertNotIn(w, b)

    def test_a_new_level_starts_with_the_faces_frame(self):
        b = body((FW / "sprites.c").read_text(), "static void show_slot(int slot, bool all)")
        self.assertLess(b.index("lv_image_set_src(s_mirror[m]"), b.index("vcface_frame_in();"))

    def test_the_face_is_drawn_where_the_bar_was(self):   # the bar leaves the face out behind it only while it's drawn itself
        self.assertIn("if (lv_obj_get_style_opa(lv_layer_top(), 0) < LV_OPA_MAX) return false;", body((FW / "ui_frost.c").read_text(), "static bool hole_ok(const slot_t *s)"))


if __name__ == "__main__":
    unittest.main()
