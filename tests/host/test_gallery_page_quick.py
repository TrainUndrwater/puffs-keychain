"""Gallery's swipe while a drawing's full picture isn't there yet (28 Dec: 4-7 fps right after a turn, the one just
turned to and its neighbour both scaled 3x by LVGL in every frame, and no block for "enlarge once"). Both thumbnails are
now drawn as Faces draws its own, by rows straight into the strip, with no memory at all. The real swipe functions of
gallery.c with a real touch in real LVGL: LVGL never scales while it moves, the pixels are right, smooth again at rest."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

import lvgl_host as H

G = (H.FW / "gallery.c").read_text()
FNS = ["static bool settling(void)", "static lv_image_dsc_t px_dsc(", "static int32_t px_scale(", "static void nb_drop(int k)", "static void view_close(void)",
       "static void page_put(", "static void thumb_quick_cb(", "static void thumb_quick(", "static lv_obj_t *side_make(", "static void page_begin(", "static void page_apply(", "static void page_settled(",
       "static void page_release(", "static void view_event_cb("]


def body(head):
    """func(), or a one-line function"""
    i = G.index(head)
    while G[i:G.index("\n", i)].split("//")[0].rstrip().endswith(";"):   # a forward declaration
        i = G.index(head, i + 1)
    line = G[i:G.index("\n", i) + 1]
    return line if re.search(r"\}\s*(//.*)?$", line.rstrip()) else H.func(G, head)


DRAG = (H.FW / "ui_drag.c").read_text()
PROG = r'''
#include "lvgl.h"
#include "misc/cache/instance/lv_image_cache.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gallery_logic.h"
#include "pal_fast_logic.h"
#include "src/draw/lv_draw_private.h"
#include "ui_carousel.h"
#include "ui_drag.h"
#include "drag_logic.h"
#define UI_PAGER_W 466
#define PSRAM_ROOM_SPARE (16 * 1024)
#define DRAG_START_PX 10
#define DRAG_CLOSE_PX 90
#define SPR_LEND_GVIEW 1
static uint32_t T; static uint32_t tick(void) { return T; }
static long long esp_timer_get_time(void) { return T * 1000LL; }
static void use_log(const char *f, ...) { va_list a; va_start(a, f); char b[400]; vsnprintf(b, 400, f, a); va_end(a); printf("log %s\n", b); }
static void ui_meas_begin(const char *n) {} static void ui_meas_end(const char *n) {}
static void bsp_display_lock(int t) {} static void bsp_display_unlock(void) {}
static int asks; static void *bigbuf_get_if_room(size_t n, size_t spare) { asks++; return NULL; }
static void bigbuf_put(void *p) {}
static bool ui_layer_drain(lv_layer_t *l, const char *w) { while (l->draw_task_head) { lv_draw_dispatch_wait_for_request(); lv_draw_dispatch(); } return true; }
#define N 5
static lv_obj_t *s_view, *s_vimg, *s_dots, *s_pill, *s_plabel, *s_ptime, *s_side[2];
static uint16_t *s_thumb[N], *s_full, *s_nb[2]; static lv_image_dsc_t s_tdsc[N], s_fdsc, s_nbdsc[2];
static uint32_t s_tile_id[N], s_full_id, s_nb_id[2], s_want_full, s_pg_frames, s_pg_held_frames;
static int s_tiles = N, s_cur, s_pg_to, s_pg_held_ms;
static uint32_t s_quick; static float s_pg_x; static int64_t s_pg_us, s_drag_us; static uint32_t s_drag_frames;
static void home_mic_hide_now(void) {} static bool voicechat_bar_home(void) { return false; } static void seen_set(uint32_t id, bool open) {}
static bool s_shrinking, s_call_held;
static bool s_paging, s_growing, s_dragging, s_dragged, s_pal_lent; static ui_drag_t s_pg, s_dg; static lv_point_t s_drag_down;
static void give_end(void) {} static void anim_stop(void) {} static void grow_free(void) {} static void arena_lend(int a, bool b) {} static void gallery_seen(uint32_t i, bool o) {}
static void lock(void) {} static void unlock(void) {} static void window_update(void) {} static void drag_release(void) {}
static int landed = -1;
static void view_show(int i) { landed = i; s_cur = i; lv_obj_set_style_translate_x(s_vimg, 0, 0); }
static void page_settled(void *o);
@@FNS@@
static uint16_t *fb; static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { lv_display_flush_ready(d); }
static lv_point_t F; static bool down;
static void rd(lv_indev_t *i, lv_indev_data_t *d) { d->point = F; d->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED; }
static lv_indev_t *in;
static void frame(void) { T += 20; lv_indev_read(in); lv_timer_handler(); lv_refr_now(NULL); }
static void settle(void) { for (int i = 0; i < 150; i++) frame(); }
static uint32_t q0;   // quick draws since the last rep
static void rep(const char *w) { printf("%s asks %d quick %d paging %d landed %d cur %d\n", w, asks, (int)(s_quick - q0), s_paging, landed, s_cur); q0 = s_quick; }
// the glass against a thumbnail stretched at strip x0, nearest pixel (within one source pixel of LVGL's own rounding)
static void check(const char *w, int i, int x0) {
    int bad = 0, n = 0;
    for (int y = 5; y < 460; y += 7) for (int x = 3; x < 463; x++) if (x - x0 >= 2 && x - x0 < 464) {
        n++; int sy = y * 155 / 466, sx = (x - x0) * 155 / 466, ok = 0;
        for (int a = -1; a <= 1; a++) for (int b = -1; b <= 1; b++) if (sy + a >= 0 && sy + a < 155 && sx + b >= 0 && sx + b < 155) ok |= fb[y * 466 + x] == s_thumb[i][(sy + a) * 155 + sx + b];
        bad += !ok; }
    printf("%s %d of %d wrong\n", w, bad, n);
}
int main(int c, char **v)
{
    const char *m = v[1];
    lv_init(); lv_tick_set_cb(tick);
    fb = calloc(466 * 466, 2);
    lv_display_t *d = lv_display_create(466, 466); lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, fb, NULL, 466 * 466 * 2, LV_DISPLAY_RENDER_MODE_DIRECT); lv_display_set_flush_cb(d, flush);
    in = lv_indev_create(); lv_indev_set_type(in, LV_INDEV_TYPE_POINTER); lv_indev_set_read_cb(in, rd);
    for (int i = 0; i < N; i++) {
        s_tile_id[i] = 10 + i; s_thumb[i] = malloc(GALLERY_THUMB_BYTES);
        for (int k = 0; k < 155 * 155; k++) s_thumb[i][k] = (uint16_t)(k * 31 + i * 9973);
        s_tdsc[i] = px_dsc(s_thumb[i], 155);
    }
    s_cur = !strcmp(m, "first") ? 0 : 2;
    s_full = calloc(464 * 464, 2); s_fdsc = px_dsc(s_full, 464); s_full_id = s_tile_id[s_cur];
    s_view = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(s_view); lv_obj_set_size(s_view, 466, 466);
    lv_obj_remove_flag(s_view, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(s_view, view_event_cb, LV_EVENT_ALL, NULL);
    s_vimg = lv_image_create(s_view); lv_image_set_src(s_vimg, &s_fdsc); lv_obj_center(s_vimg); thumb_quick(s_vimg);
    s_pill = lv_obj_create(s_view); lv_obj_add_flag(s_pill, LV_OBJ_FLAG_HIDDEN);
    bool nofull = !strncmp(m, "nofull", 6);   // just turned to: its own full picture is still decoding
    if (nofull) { s_full = NULL; lv_image_set_antialias(s_vimg, true); lv_image_set_src(s_vimg, &s_tdsc[s_cur]); lv_image_set_scale(s_vimg, 256 * 466 / 155); }
    if (!strcmp(m, "ready")) { s_nb[1] = calloc(464 * 464, 2); s_nb_id[1] = s_tile_id[3]; s_nbdsc[1] = px_dsc(s_nb[1], 464); }
    const char *base = nofull && m[6] ? m + 6 : m; m = base;
    int dir = !strcmp(m, "right") || !strcmp(m, "first") ? 1 : -1;
    frame();
    F = (lv_point_t){ 233 - dir * 130, 233 }; down = true; frame();
    int far = !strcmp(m, "back") ? 60 : 280;
    for (int i = 1; i <= 8; i++) { F.x = 233 - dir * 130 + dir * far * i / 8; frame(); }
    rep("mid");
    int k = dir < 0 ? 1 : 0;
    if (s_side[k] && !s_nb[k]) check("side", k ? s_cur + 1 : s_cur - 1, lv_obj_get_style_translate_x(s_side[k], 0));
    if (nofull) check("open", s_cur, lv_obj_get_style_translate_x(s_vimg, 0));
    if (!strcmp(m, "cancel")) {   // the touch lost to something that came over it: LVGL's own PRESS_LOST
        lv_obj_remove_flag(s_view, LV_OBJ_FLAG_PRESS_LOCK);
        lv_obj_t *o = lv_obj_create(lv_layer_top()); lv_obj_set_size(o, 466, 466); lv_obj_set_style_opa(o, 0, 0);
        settle(); rep("lost"); down = false; frame();
    } else if (!strcmp(m, "close")) { view_close(); rep("closed"); down = false; settle(); }
    else if (!strcmp(m, "closesettle")) { down = false; frame(); frame(); rep("settling"); view_close(); rep("closed"); settle(); }
    else if (!strcmp(m, "dropped")) {   // LVGL lets go of the touch and says nothing
        lv_indev_reset(in, NULL); lv_indev_wait_release(in); frame(); down = false; frame(); rep("silent");
        down = true; frame(); rep("pressed"); down = false; settle();
    } else if (!strcmp(m, "turn")) {
        for (int i = 0; i < 12; i++) { F.x += 40; if (F.x > 460) F.x = 460; frame(); }
        rep("turned"); check("other", s_cur - 1, lv_obj_get_style_translate_x(s_side[0], 0)); down = false; settle(); }
    else { down = false; settle(); }
    rep("end");
    if (s_view) lv_obj_invalidate(s_view);
    frame(); rep("rest");
    return 0;
}
'''


def prog():
    p = PROG.replace("@@FNS@@", "\n".join(body(f) for f in FNS))
    drag = "".join(H.func(DRAG, h) for h in ("void ui_drag_begin(", "int32_t ui_drag_move("))
    drag += re.search(r"float ui_drag_velocity\(.*", DRAG).group(0) + "\n"
    return p.replace("static void anim_stop(void) {}", drag + "static void anim_stop(void) {}", 1)


@unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
class Swipe(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.t = tempfile.TemporaryDirectory()
        a, inc = H.lib()
        Path(cls.t.name, "t.c").write_text(prog())
        logic = [H.FW / f for f in ("gallery_logic.c", "ui_carousel.c", "gesture_physics.c", "ui_carousel_logic.c") if (H.FW / f).exists()]
        subprocess.run(["cc", *inc, "-fsanitize=address", f"-I{H.FW}", cls.t.name + "/t.c", *map(str, logic), str(a), "-lm", "-o", cls.t.name + "/t"], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.t.cleanup()

    def go(self, mode):
        r = subprocess.run([self.t.name + "/t", mode], capture_output=True, text=True, timeout=20)
        self.assertEqual(r.returncode, 0, r.stderr[-1500:])
        st = {}
        for l in r.stdout.splitlines():
            w = l.split()
            if len(w) > 3 and w[1] == "asks":
                st[w[0]] = {w[i]: int(w[i + 1]) for i in range(1, len(w), 2)}
        self.assertEqual(st["end"]["asks"], 0, r.stdout)      # no memory asked for, whatever happens
        self.assertEqual((st["end"]["paging"], st["rest"]["quick"]), (0, 0), r.stdout)   # at rest: LVGL's own draw
        return st, r.stdout

    def right(self, out, what):
        self.assertRegex(out, rf"\n{what} 0 of [1-9]\d+ wrong")

    def test_neighbour_drawn_by_rows(self):
        for mode, to in (("left", 3), ("right", 1)):
            st, out = self.go(mode)
            self.assertGreaterEqual(st["mid"]["quick"], 7, out)   # every move
            self.right(out, "side")
            self.assertEqual(st["end"]["landed"], to, out)
            self.assertIn("sides thumb/thumb, open full", out)

    def test_right_after_a_turn(self):
        """8:53: the open one is still its thumbnail too: both by rows, never LVGL's transform"""
        for mode, to in (("nofull", 3), ("nofullright", 1), ("nofullback", -1)):
            st, out = self.go(mode)
            self.assertGreaterEqual(st["mid"]["quick"], 12, out)   # both, every move that shows both
            self.right(out, "side")
            self.right(out, "open")
            self.assertEqual(st["end"]["landed"], to, out)
            self.assertIn("open thumb", out)

    def test_every_way_out(self):
        for mode in ("cancel", "dropped", "close", "closesettle", "nofullcancel", "nofulldropped", "nofullclose"):
            if "close" in mode:
                continue
            st, out = self.go(mode)
            self.assertEqual(st["mid"]["paging"], 1, out)
        st, out = self.go("cancel")
        self.assertEqual(st["lost"]["paging"], 0, out)
        st, out = self.go("dropped")
        self.assertEqual((st["silent"]["paging"], st["pressed"]["paging"]), (1, 0), out)

    def test_app_closes_mid_swipe(self):
        for mode in ("close", "closesettle", "nofullclose", "nofullclosesettle"):
            r = subprocess.run([self.t.name + "/t", mode], capture_output=True, text=True, timeout=20)
            self.assertEqual(r.returncode, 0, r.stderr[-1500:])
            self.assertRegex(r.stdout, r"\nclosed asks 0 quick \d+ paging 0")

    def test_decoded_neighbour_is_a_plain_copy(self):
        st, out = self.go("ready")
        self.assertEqual(st["mid"]["quick"], 0, out)

    def test_finger_turns_back(self):
        st, out = self.go("turn")
        self.right(out, "other")

    def test_past_the_first_one(self):
        self.assertEqual(self.go("first")[0]["mid"]["quick"], 0)   # nothing on that side


class Present(unittest.TestCase):
    """In the build: drawn by rows for the open one and both sides, and no borrowed block left anywhere"""
    def test_wired(self):
        self.assertIn("thumb_quick(im);", body("static lv_obj_t *side_make("))
        self.assertIn("thumb_quick(s_vimg);", body("static void view_show(int i)"))
        b = body("static void thumb_quick_cb(")
        self.assertIn("pal_fast_wanted(s_paging || s_dragging || s_shrinking,", b)   # and on its way into its tile (10-16 fps through LVGL)
        self.assertLess(b.index("ui_layer_drain("), b.index("pal_fast_blit("))
        self.assertLess(b.index("pal_fast_blit("), b.index("lv_event_stop_processing(e);"))
        for f in ("gallery.c", "gallery.h", "live.c", "main.c"):
            self.assertNotIn("gallery_page_yield", (H.FW / f).read_text())


if __name__ == "__main__":
    unittest.main()
