"""Memory batch 2 (27 Dec, approved medium items): big PSRAM pieces held only while used. Presence and logic
checks, one class per change; each lazy piece fails softly (never blocks a call, recording or chime)."""
import os
import pathlib
import subprocess
import tempfile
import unittest

M = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


def rd(n):
    return (M / n).read_text()


def body(src, sig):
    b = src[src.index(sig):]
    return b[:b.index("\n}\n")]


def run_c(prog):
    with tempfile.TemporaryDirectory() as d:
        src, exe = os.path.join(d, "t.c"), os.path.join(d, "t")
        pathlib.Path(src).write_text(prog)
        subprocess.run(["cc", "-std=c11", "-O1", "-Wall", "-Werror", "-I", str(M), src, "-o", exe], check=True)
        return subprocess.run([exe], capture_output=True, text=True)


BANDS_PROG = r'''
#include <stdio.h>
#include "chat_bands_logic.h"
typedef struct { bool ready; size_t free_b, after_rescue, need; int sets, rescues; size_t floors[4]; } h_t;
static bool rdy(void *c) { return ((h_t *)c)->ready; }
static bool set(void *c, size_t floor) {
    h_t *h = c; h->floors[h->sets++] = floor;
    if (h->free_b < h->need + floor) return false;
    h->ready = true; h->free_b -= h->need; return true;
}
static void res(void *c) { h_t *h = c; h->rescues++; h->free_b = h->after_rescue; }
static int go(h_t *h, bool call) { chat_bands_ops_t o = { rdy, set, res, call, h }; return chat_bands_take(&o); }
int main(void) {
    size_t need = 141 * 1024;
    h_t h = { .free_b = 4096 * 1024, .need = need };
    if (go(&h, false) != CB_TAKEN || h.sets != 1 || h.floors[0] != CHAT_BANDS_FLOOR_KB * 1024) { puts("FIRST"); return 1; }
    /* again while held: nothing done (a double take is free) */
    if (go(&h, false) != CB_HELD || h.sets != 1) { puts("HELD"); return 1; }
    /* short: the rescue first, then the least floor: the gradient gets the memory */
    h = (h_t){ .free_b = need + 10 * 1024, .after_rescue = need + 90 * 1024, .need = need };
    if (go(&h, false) != CB_TAKEN_RESCUED || h.rescues != 1 || h.floors[1] != CHAT_BANDS_RESCUE_KB * 1024) { puts("RESCUE"); return 1; }
    /* the rescue gives too little: flat, after exactly one rescue */
    h = (h_t){ .free_b = need, .after_rescue = need + 1024, .need = need };
    if (go(&h, false) != CB_FLAT || h.rescues != 1 || h.sets != 2 || h.ready) { puts("FLAT"); return 1; }
    /* in a call: no rescue (the call's room is its own), flat */
    h = (h_t){ .free_b = need, .after_rescue = 8 << 20, .need = need };
    if (go(&h, true) != CB_FLAT || h.rescues != 0 || h.sets != 1) { puts("CALL"); return 1; }
    /* the free decision: never while a view shows, never inside the grace, never twice (not ready: nothing) */
    if (chat_bands_should_free(true, true, 100000, 0)) { puts("SHOWS"); return 1; }
    if (chat_bands_should_free(true, false, 1000, 0)) { puts("GRACE"); return 1; }
    if (!chat_bands_should_free(true, false, CHAT_BANDS_GRACE_MS, 0)) { puts("DUE"); return 1; }
    if (chat_bands_should_free(false, false, 100000, 0)) { puts("DOUBLE"); return 1; }
    /* wrap of the ms clock */
    if (chat_bands_should_free(true, false, 5, 0xFFFFFFF0u)) { puts("WRAP"); return 1; }
    /* closed mid-open: taken, the view hidden at once, freed only after the grace, then taken again cleanly */
    h = (h_t){ .free_b = 4096 * 1024, .need = need };
    go(&h, false);
    if (chat_bands_should_free(h.ready, false, 10, 0)) { puts("MIDOPEN"); return 1; }
    if (chat_bands_should_free(h.ready, false, CHAT_BANDS_GRACE_MS + 10, 0)) { h.ready = false; h.free_b += need; }
    if (h.ready || go(&h, false) != CB_TAKEN) { puts("RETAKE"); return 1; }
    puts("ok");
    return 0;
}
'''


class ChatBandsLazy(unittest.TestCase):
    def test_logic(self):
        r = run_c(BANDS_PROG)
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("ok", r.stdout)

    def test_nothing_taken_at_boot(self):
        nav = rd("nav.c")
        bc = body(nav, "static void build_chat(void)")
        self.assertNotIn("ui_backdrop_set(", bc)
        self.assertIn("nav_chat_bands_view(s_chat_bg);", bc)
        self.assertNotIn("CHAT_BACK_FLOOR", nav)
        self.assertNotIn("STACK_BACK_FLOOR", rd("watch.c"))

    def test_every_view_registered_and_takes(self):
        nav, watch, vn = rd("nav.c"), rd("watch.c"), rd("vnotes_app.c")
        self.assertIn("nav_chat_bands_view(s_apps_bg);", nav)
        self.assertIn("nav_chat_bands_view(s_stack_bg);", watch)
        self.assertIn("nav_chat_bands_view(s_list_bg);", vn)
        self.assertIn("bool on = !s_light && nav_chat_bands_take();", body(nav, "static void apps_backdrop_sync(void)"))
        self.assertIn("if (on && nav_chat_bands_take()) {", body(watch, "static void stack_backdrop(bool on)"))
        self.assertIn("show(s_list_bg, nav_chat_bands_take());", body(vn, "void vnapp_shown(void)"))
        # every ui_backdrop_create of the shared bands is registered (a view missed would see them freed under it)
        for name, src in (("nav.c", nav), ("watch.c", watch), ("vnotes_app.c", vn)):
            self.assertEqual(src.count("ui_backdrop_create(nav_chat_bands()") + src.count("ui_backdrop_create(&s_chat_bd"),
                             src.count("nav_chat_bands_view(s_"), name)

    def test_gradient_first_at_messages_open(self):
        nav = rd("nav.c")
        ap = body(nav, "static void apply_sheet(int which, float v)")
        self.assertLess(ap.index("nav_chat_bands_take();"), ap.index("chat_restore_once();"))   # before the rows
        os_ = body(nav, "static void open_shot_take(void)     //")
        self.assertLess(os_.index("nav_chat_bands_take();"), os_.index("ui_slide_bands("))
        self.assertIn("ok = nav_chat_bands_take();", body(nav, "static void chat_backdrop(bool opening)\n{"))

    def test_take_rescue_logs_and_free(self):
        nav = rd("nav.c")
        t = body(nav, "bool nav_chat_bands_take(void)")
        self.assertIn("live_busy()", t)   # no rescue in a call
        self.assertIn('use_log("chat bands: flat fallback (largest %u KB)"', t)
        self.assertIn('use_log("chat bands: taken %d ms', t)
        self.assertIn("mem_rescue_give(); bigbuf_trim_all();", body(nav, "static void cb_rescue(void *c)"))
        tick = body(nav, "static void bands_tick(lv_timer_t *t)")
        self.assertIn("chat_bands_should_free(ui_backdrop_ready(&s_chat_bd), shows", tick)
        self.assertIn("ui_backdrop_free(&s_chat_bd);", tick)
        self.assertIn('use_log("chat bands: freed', tick)
        # a deleted view leaves the list (no dangling pointer)
        self.assertIn("LV_EVENT_DELETE", body(nav, "void nav_chat_bands_view(lv_obj_t *o)"))

    def test_alerts_pull_takes_and_ahead_does_not_churn(self):
        w = rd("watch.c")
        pb = body(w, "void watch_pull_begin(void)")
        self.assertLess(pb.index("nav_chat_bands_take();"), pb.index("list_open(P_NOW);"))
        self.assertIn("if (back && s_pull_live[0]) nav_chat_bands_take();", body(w, "static void pull_pic_drop(bool back)"))
        self.assertNotIn("ui_backdrop_ready(nav_chat_bands())", w)


class ClipJpegPerClip(unittest.TestCase):
    """The camera/drawing clip's 128 KB JPEG in-buffer: no longer from boot; from PSRAM's top at the first frame, freed
    after the idle minute (camplay.c). No room: the frame pool's spares once, then the still stays (never a failed ask)."""

    def test_not_taken_at_boot(self):
        self.assertNotIn("camplay_jpg_keep", rd("main.c"))
        self.assertNotIn("camplay_jpg_keep", rd("camplay.h"))
        self.assertNotIn("s_jpg_kept", rd("camplay.c"))

    def test_taken_from_the_top_with_room_only(self):
        c = rd("camplay.c")
        t = body(c, "static uint8_t *jpg_take(void)")
        self.assertLess(t.index("heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) >= JPG_MAX + PSRAM_ROOM_SPARE"),
                        t.index("psram_top_alloc(JPG_MAX)"))   # never a failed ask (mem_rescue's block stays)
        self.assertIn("bigbuf_trim_all();", t)
        self.assertNotIn("mem_rescue_give", t)   # a clip isn't worth the last-resort block
        self.assertIn("if (!s_jpg) s_jpg = jpg_take();", body(c, "static bool jpg_buf(void)"))

    def test_freed_after_the_idle_minute_once(self):
        c = rd("camplay.c")
        r = body(c, "static void idle_release(void)")
        self.assertIn("bigbuf_put(s_jpg); s_jpg = NULL;", r)   # NULL after: a second release frees nothing
        self.assertIn("if ((!s_jpg && !s_dec && !s_blk && !s_shrink_acc) ||", r)
        self.assertIn("camplay_idle_release_due(s.on,", r)   # never while a clip is on
        self.assertIn("idle_release();", body(c, "void camplay_fetch(void)"))   # the worker's every wake
        self.assertIn("#define CAMPLAY_IDLE_MS 60000", rd("cam_alert_logic.h"))


LAZY_PROG = r"""
#include <stdio.h>
#include <stdlib.h>
#include "lazy_buf_logic.h"
typedef struct { size_t largest, after_trim; int allocs, trims, over; } h_t;
static size_t lg(void *c) { return ((h_t *)c)->largest; }
static void *al(void *c, size_t n) { h_t *h = c; h->allocs++; if (n > h->largest) { h->over++; return NULL; } return malloc(n); }
static void tr(void *c) { h_t *h = c; h->trims++; h->largest = h->after_trim; }
int main(void) {
    lazy_take_ops_t o; h_t h; void *p;
    h = (h_t){ .largest = 1 << 20 }; o = (lazy_take_ops_t){ lg, al, tr, &h };
    p = lazy_take(&o, 48 * 1024, 16 * 1024);
    if (!p || h.allocs != 1 || h.trims) { puts("ROOM"); return 1; } free(p);
    /* short: the frame pool's spares once, then taken */
    h = (h_t){ .largest = 50 * 1024, .after_trim = 200 * 1024 };
    p = lazy_take(&o, 48 * 1024, 16 * 1024);
    if (!p || h.trims != 1 || h.allocs != 1) { puts("TRIM"); return 1; } free(p);
    /* no room even after: NULL, and never a failed ask (mem_rescue's block stays) */
    h = (h_t){ .largest = 50 * 1024, .after_trim = 60 * 1024 };
    p = lazy_take(&o, 48 * 1024, 16 * 1024);
    if (p || h.trims != 1 || h.allocs != 0 || h.over) { puts("NONE"); return 1; }
    /* no trim given: one look only */
    h = (h_t){ .largest = 10 }; o.trim = NULL;
    if (lazy_take(&o, 4096, 0) || h.allocs) { puts("NOTRIM"); return 1; }
    /* idle: not held -> never (a double free can't happen); held and fresh -> kept; due; wrap */
    if (lazy_idle_due(false, 100000, 0, 10000)) { puts("NOTHELD"); return 1; }
    if (lazy_idle_due(true, 5000, 0, 10000)) { puts("FRESH"); return 1; }
    if (!lazy_idle_due(true, 10000, 0, 10000)) { puts("DUE"); return 1; }
    if (lazy_idle_due(true, 5, 0xFFFFFFF0u, 10000)) { puts("WRAP"); return 1; }
    puts("ok");
    return 0;
}
"""


class LazyTakeLogic(unittest.TestCase):
    def test_logic(self):
        r = run_c(LAZY_PROG)
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertIn("ok", r.stdout)


class SonosBuffersOnUse(unittest.TestCase):
    """~47 KB (rx 32, tx 6, args 6, meta 3) held from the first Wi-Fi all day: now one block from PSRAM's top, taken at
    the first speaker request, freed after SD_BUFS_IDLE_MS unused (the Music worker's every pass). No room: the Mac's way."""

    def test_not_taken_at_setup(self):
        sd = rd("sonos_direct.c")
        su = body(sd, "void sd_setup(void)")
        self.assertNotIn("bufs()", su)
        self.assertNotIn("s_rx", su)   # the card's cache read into its own small piece
        self.assertIn("heap_caps_free(t);", su)

    def test_every_user_takes_first(self):
        sd = rd("sonos_direct.c")
        self.assertIn("if (!known_ip(ip) || !sd_heap_ok() || !bufs()) { miss(", body(sd, "static bool soap("))
        self.assertLess(body(sd, "static bool avt(").index("if (!bufs()) return false;"), body(sd, "static bool avt(").index("snprintf(s_args"))
        self.assertLess(body(sd, "static void ssdp(void)").index("if (!bufs()) return;"), body(sd, "static void ssdp(void)").index("recv(s, s_rx"))
        self.assertIn("!bufs() || !sd_refresh(true)", body(sd, "sd_play_t sd_play(const char *uri"))
        self.assertIn("if (!bufs()) return 0;", body(sd, "static int enqueue("))

    def test_taken_with_room_and_freed_once(self):
        sd = rd("sonos_direct.c")
        b = body(sd, "static bool bufs(void)")
        self.assertIn("lazy_take(&o, SD_BUFS_BYTES, PSRAM_ROOM_SPARE)", b)
        self.assertIn("psram_top_alloc(n)", sd)
        i = body(sd, "void sd_bufs_idle(void)")
        self.assertIn("lazy_idle_due(s_rx != NULL,", i)
        self.assertIn("s_rx = s_tx = s_args = s_meta = NULL;", i)   # one free; the next idle sees NULL
        self.assertIn("sd_bufs_idle();", rd("music.c"))
        self.assertNotIn("heap_caps_malloc(RX_CAP", sd)



class MadeAsTheFingerLands(unittest.TestCase):
    """28 Dec: 45f6e8dd made the gradient in the drawer's first frame, 15-17 ms of it: now as the finger lands on home"""
    def test_wired(self):
        nav = (pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main" / "nav.c").read_text()
        d = nav[nav.index("static void drag_cb(lv_event_t *e)"):]
        self.assertLess(d.index("if (s_panel) return;"), d.index("bands_early();"))
        self.assertLess(d.index("bands_early();"), d.index("LV_EVENT_PRESSING"))
        b = nav[nav.index("static void bands_early(void)\n{"):]
        b = b[:b.index("\n}\n")]
        for no in ("live_busy()", "talk_busy()", "s_light", "ui_backdrop_ready(&s_chat_bd)"):
            self.assertLess(b.index(no), b.index("nav_chat_bands_take()"))
        self.assertIn("s_bands_wanted_ms -= CHAT_BANDS_GRACE_MS - CHAT_BANDS_TICK_MS;", b)   # opened nothing: back in 1-2 s


if __name__ == "__main__":
    unittest.main()
