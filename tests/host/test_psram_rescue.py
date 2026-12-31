"""27 Dec: two 20 s freezes in 'nav' (2:12 and 2:17 PM) in Music with PSRAM at 9 KB, and home without its face
after calls. LVGL keeps a draw task whose layer buffer it can't get and our draw callbacks dispatched it forever
under the display lock. Now: those waits give up after UI_DRAIN_MS; a last-resort PSRAM block is given up on any
failed allocation (mem_rescue); the bar's glass copy is its own block, only while the bar is seen; the face's
read-ahead goes while the face is covered; a face with no room to come back makes room and keeps trying; and a
silent "callsim" takes a call's memory for a soak."""
import re
import unittest
from pathlib import Path

M = Path(__file__).resolve().parents[2] / "firmware" / "main"


def read(n):
    return (M / n).read_text()


def body(src, head):
    b = src[src.index(head):]
    return b[:b.index("\n}\n")]


class DrawWaitsEnd(unittest.TestCase):
    def test_no_endless_waits(self):
        for f in sorted(M.glob("*.c")):
            if f.name == "ui_drain.c":
                continue
            self.assertNotRegex(f.read_text(), r"while\s*\(\s*layer->draw_task_head\s*\)", f.name)

    def test_bounded(self):
        h, c = read("ui_drain.h"), read("ui_drain.c")
        self.assertIn("#define UI_DRAIN_MS 1000", h)
        d = body(c, "bool ui_layer_drain(lv_layer_t *layer, const char *who)")
        self.assertIn("esp_timer_get_time() - t0 > UI_DRAIN_MS * 1000LL", d)
        self.assertIn("return false;", d)
        self.assertIn('"ui_drain.c"', read("CMakeLists.txt"))
        for f, who in (("music.c", "music ring"), ("music.c", "music volume"), ("ui_slide.c", "slide"),
                       ("nav.c", "sheet fold"), ("ui_cache.c", "cache picture"), ("ui_backdrop.c", "backdrop"),
                       ("ui_frost.c", "glass"), ("voicechat_face.c", "voice face")):
            src = read(f)
            self.assertIn('ui_layer_drain(layer, "%s")' % who, src)
            self.assertIn('#include "ui_drain.h"', src)

    def test_cache_picture_not_on_the_stack(self):
        # a draw left waiting still points at the picture: its description lives with the pixels, never freed then
        c = read("ui_cache.c")
        self.assertIn("lv_image_dsc_t *pic = (lv_image_dsc_t *)(px + bytes);", c)
        self.assertIn('if (!ui_layer_drain(layer, "cache picture")) return;\n    lv_image_cache_drop(pic);\n    heap_caps_free(px);', c)
        self.assertNotIn("lv_image_dsc_t pic = { 0 };", c)


class LastResort(unittest.TestCase):
    def test_block_and_hook(self):
        c, h = read("mem_rescue.c"), read("mem_rescue.h")
        self.assertIn("#define MEM_RESCUE_KB        64", h)
        cb = body(c, "static void failed_cb(size_t size, uint32_t caps, const char *fn)")
        self.assertIn("if (size < MEM_RESCUE_MIN_B || (caps & MALLOC_CAP_RETENTION)) return;", cb)
        self.assertIn("atomic_exchange(&s_res, NULL)", cb)
        self.assertIn("heap_caps_free(p)", cb)
        for s in ("use_log", "ESP_LOG", "bsp_display_lock", "heap_caps_malloc"):
            self.assertNotIn(s, cb)   # only the free and the wake inside the failing allocation
        init = body(c, "void mem_rescue_init(void)")
        self.assertIn("heap_caps_register_failed_alloc_callback(failed_cb);", init)
        task = body(c, "static void rescue_task(void *arg)")
        self.assertIn("bigbuf_trim_all();", task)
        self.assertIn("|| live_busy() ||", task)   # not taken again during a call
        self.assertNotIn("bsp_display_lock", task)
        self.assertIn("mem_rescue_init();", read("main.c"))
        self.assertIn('"mem_rescue.c"', read("CMakeLists.txt"))
        start = body(read("live.c"), "bool live_start(const char *voice, const char *from, const char *about)")
        self.assertIn("mem_rescue_give();", start)


class BarGlassOnlyWhileSeen(unittest.TestCase):
    def test_own_block(self):
        f = read("ui_frost.c")
        self.assertIn("#define UI_FROST_ALLOC (UI_FROST_AREA + UI_FROST_PIC_ALL + UI_FROST_PICS * UF_SPAN_BYTES(UI_FROST_MAX_H))", f)
        self.assertIn("#define UI_FROST_PIC_ALL (UI_FROST_PICS * UF_PIC_BYTES(UI_FROST_MAX_H, UI_FROST_MAX_H))", f)
        drop = body(f, "static void bar_drop_cb(lv_timer_t *t)")
        self.assertIn("!lv_obj_is_visible(s->obj)", drop)
        self.assertIn("bar_pic_drop(s);", drop)
        take = body(f, "static void bar_pic_take(slot_t *s)")
        self.assertIn("s->g.fresh = true;", take)   # blurred (filled) before it is ever shown
        self.assertIn("s_bar_drop = lv_timer_create(bar_drop_cb, UI_FROST_BAR_DROP_MS, NULL);", f)
        self.assertIn("bar_pic_drop(s);", body(f, "static void del_cb(lv_event_t *e)"))
        self.assertIn("bar_pic_drop(&s_slot[i]);", body(f, "void ui_frost_release(void)"))


class FaceRoom(unittest.TestCase):
    def test_ring_goes_while_covered(self):
        s = read("sprites.c")
        self.assertIn("#define RA_COVER_HOLDS (~(7u | 32u | 64u | 512u | 2048u) & 0xFFFFu)", s)
        self.assertIn("if ((s_hold & RA_COVER_HOLDS) && s_ra[0]) {\n                if (f) ra_detach(fileno(f));\n                ra_free();", s)

    def test_comes_back(self):
        s = read("sprites.c")
        comp = body(s, "static void frames_compact(void)")
        for x in ("ra_free();", "bigbuf_trim_all();", "mem_rescue_give();", "watch_warm_free();", "FACE_COMPACT_MS * 1000LL"):   # (every 1 s since 27 Dec 14:42: test_face_watch.py)
            self.assertIn(x, comp)
        self.assertIn("if (was_out && pool_ok) frames_compact();", body(s, "static bool frames_rebuild(void)"))
        self.assertIn("if (!s_resize_w && !frames_rebuild()) { ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(FACE_RETRY_MS)); continue; }", s)   # keeps trying


class CallSim(unittest.TestCase):
    def test_silent_and_in_order(self):
        live = read("live.c")
        sim = body(live, "static void sim_task(void *arg)")
        for x in ("audio_live", "esp_http_client", "live_rtc", "audio_chime", "ui_micro_buzz", "haptic"):
            self.assertNotIn(x, sim)
        order = [sim.index(x) for x in ('mem_map("callsim start")', "early_keep = psram_top_alloc", "call_room(live_gate_block(",
                                         "ring_keep = psram_top_alloc", "sdp_keep = psram_top_alloc", "face_back(false);",
                                         "face_back(true);", 'mem_map("callsim end")', "atomic_store(&s_busy, false);")]
        self.assertEqual(order, sorted(order))
        start = body(live, "bool live_sim_start(void)")
        self.assertIn("atomic_exchange(&s_busy, true)", start)   # never with a real call
        self.assertIn("watch_warm_free();", start)
        nav = read("nav.c")
        self.assertIn('if (!strcmp(what, "callsim")) return live_sim_start();', nav)
        # Music's soak commands are there already (no touches, no speaker calls)
        mus = read("music.c")
        for x in ('"musicsheet "', '"musicvol 1"', '"musicpage "'):
            self.assertIn(x, mus)

    def test_call_maps(self):
        task = read("live.c")
        task = task[task.index("static void live_task(void *arg)"):]
        task = task[:task.index("vTaskDeleteWithCaps(NULL);")]
        self.assertLess(task.index('mem_map("call start");'), task.index("call_room("))
        self.assertLess(task.index("mem_end(in0);"), task.index('mem_map("call end");'))


if __name__ == "__main__":
    unittest.main()
