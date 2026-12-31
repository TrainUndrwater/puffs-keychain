"""28 Dec: a clip closed and home had no face for 0.35 s. PSRAM wasn't short: the clip's decoder was mid-frame with
one of the face's own two blocks, the face's first try found only one, and it slept 250 ms. And every clip's still was a
third 424 KB from the heap beside that pair. bigbuf.c, frames_rebuild and camera_still's own code run here, with a
stand-in heap in pieces."""
import ctypes, pathlib, re, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
STILL = 464 * 464 * 2 + 16


def src(f):
    return (FW / f).read_text()


def fn(s, head):
    s = s[s.index(head):]
    return s[:s.index("\n}\n") + 3]


H = r'''
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include "bigbuf.h"
#include "bigbuf_logic.h"
int live_mem_state(void) { return 0; }
bool calm_call_live(int s) { return s >= 1 && s <= 3; }
int64_t t_us; size_t t_free = 1127 << 10, t_largest = 576 << 10; int t_allocs, t_compacts, t_wakes, t_norooms, t_waits;
void *heap_caps_aligned_alloc(size_t a, size_t n, int c) { (void)c; if (n > t_largest) return NULL; t_allocs++; return aligned_alloc(a, (n + a - 1) / a * a); }
void *heap_caps_malloc(size_t n, int c) { return heap_caps_aligned_alloc(16, n, c); }
void heap_caps_free(void *p) { free(p); }
size_t heap_caps_get_free_size(int c) { (void)c; return t_free; }
size_t heap_caps_get_largest_free_block(int c) { (void)c; return t_largest; }
int64_t esp_timer_get_time(void) { return t_us; }
void use_log(const char *f, ...) { if (strstr(f, "no room to come back")) t_norooms++; }
#define MALLOC_CAP_SPIRAM 1
'''
FACE = r'''
#define perf_note(...) ((void)0)
#define bsp_display_lock(x) ((void)0)
#define bsp_display_unlock() ((void)0)
#define mem_note(x) ((void)0)
#define mem_map(x) ((void)0)
static uint8_t *s_buf[2]; static int s_w = 456, s_h = 380; static struct { void *data; } s_dsc[2];
static bool s_rel_failed, s_rel_said; static int64_t s_rel_fail_since;
static struct { int lock; } s_ho;
static void frames_compact(void) { t_compacts++; }
static void woke(void) { t_wakes++; }
void face_start(void) { bigbuf_fixed_init(); bigbuf_fixed_on_back(woke); for (int i = 0; i < 2; i++) s_buf[i] = bigbuf_face_get(s_w * s_h * 2, true, true); }
void face_let(int i) { bigbuf_put(s_buf[i]); s_buf[i] = NULL; }
void face_closed(void) { s_rel_failed = false; }
'''
STILLC = r'''
#define CAM_ALERT_PX 464
#define CAM_STILL_PX 352
#define HTTP_METHOD_GET 0
#define PSRAM_ROOM_SPARE 16384
#define camplay_fits(f, l, side, n) ((l) >= (size_t)(side) * (side) * 2 + 16)
bool t_talk, t_lend = true, t_wait = true, t_got = true; int t_back, t_whole; static bool lent_one;
bool talk_busy(void) { return t_talk; }
bool live_busy(void) { return false; }
void warm_free_keep(void) {}
bool cam_alert_id_ok(const char *i) { return *i; }
void face_let(int i);
bool cam_alert_borrow_still(size_t n) { (void)n; if (!t_lend) return false; bigbuf_fixed_lend(true); face_let(1); lent_one = true; return true; }
bool cam_alert_make_room_still(size_t n) { return cam_alert_borrow_still(n); }
void cam_alert_make_room(bool on) { if (on) t_whole++; else { t_back++; bigbuf_fixed_lend(false); } }
bool still_room_wait(bool one) { (void)one; return t_wait; }
void *psram_malloc_if_room(size_t n, size_t s) { return t_largest >= n + s ? malloc(n) : NULL; }
int camplay_still_read(const char *i, uint8_t *b, int c) { (void)i; (void)b; (void)c; return t_got ? 1000 : 0; }
bool local_has(const char *i) { (void)i; return true; }
int request_st(const char *p, int m, void *a, int b, void *c, int d, char *e, int f, int g, int *h) { return 0; }
bool camplay_decode_still_full(const uint8_t *j, int n, uint16_t *p) { return true; }
bool camplay_decode_still(const uint8_t *j, int n, uint16_t *p) { return true; }
bool camplay_still_save(const char *i, const uint8_t *j, int n) { return true; }
#include <stdio.h>
'''


class Runs(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = tempfile.TemporaryDirectory()
        d = pathlib.Path(cls.d.name)
        (d / "sys").mkdir()
        (d / "sys" / "lock.h").write_text("typedef int _lock_t;\n#define _lock_acquire(l) ((void)(l))\n#define _lock_release(l) ((void)(l))\n")
        (d / "esp_heap_caps.h").write_text("#pragma once\n#include <stddef.h>\n#define MALLOC_CAP_SPIRAM 1\nvoid *heap_caps_aligned_alloc(size_t, size_t, int); void heap_caps_free(void *);\n"
                                           "size_t heap_caps_get_free_size(int); size_t heap_caps_get_largest_free_block(int);\n")
        (d / "esp_timer.h").write_text("#pragma once\n#include <stdint.h>\nint64_t esp_timer_get_time(void);\n")
        w = src("watch.c")
        px = fn(w, "static uint16_t *still_px(")
        still = fn(w, "static uint16_t *camera_still(").replace("static uint16_t *camera_still", "uint16_t *camera_still", 1)
        full = re.search(r"#define STILL_FULL_BYTES .*", w)[0]
        reb = fn(src("sprites.c"), "static bool frames_rebuild(void)").replace("static bool", "bool", 1)
        (d / "t.c").write_text(H + FACE + reb + STILLC + full + "\n" + px + still)
        cls.so = d / "t.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-w", "-I", str(d), "-I", str(FW), str(d / "t.c"), str(FW / "bigbuf.c"),
                        str(FW / "bigbuf_logic.c"), "-o", str(cls.so)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.d.cleanup()

    def setUp(self):   # a fresh copy each: its statics start over
        import shutil
        p = pathlib.Path(tempfile.mkdtemp(dir=self.d.name)) / "t.so"
        shutil.copy(self.so, p)
        L = self.L = ctypes.CDLL(str(p))
        V, S, B = ctypes.c_void_p, ctypes.c_size_t, ctypes.c_bool
        for f, r, a in (("bigbuf_get", V, [S, B]), ("bigbuf_put", None, [V]), ("bigbuf_fixed_lend", None, [B]), ("frames_rebuild", B, []),
                        ("bigbuf_pooled", S, []), ("camera_still", V, [ctypes.c_char_p, V, V, V]), ("face_let", None, [ctypes.c_int])):
            getattr(L, f).restype, getattr(L, f).argtypes = r, a
        self.set("t_largest", 4 << 20, ctypes.c_size_t)
        L.face_start()
        self.set("t_largest", 576 << 10, ctypes.c_size_t)   # in pieces, as at 8:44
        self.set("t_allocs", 0)

    def set(self, n, v, t=ctypes.c_int):
        t.in_dll(self.L, n).value = v

    def got(self, n):
        return ctypes.c_int.in_dll(self.L, n).value

    def still(self):
        side = ctypes.c_int()
        return self.L.camera_still(b"abc", None, None, ctypes.byref(side)), side.value

    def clip(self):
        """a still, then the player lands and lends the pair: the clip's two buffers"""
        a, side = self.still()
        self.assertEqual(side, 464)
        self.L.bigbuf_fixed_lend(True)
        self.L.face_let(0)
        return a, self.L.bigbuf_get(STILL, False)

    def test_a_clip_takes_nothing_from_the_heap(self):
        a, b = self.clip()
        self.assertTrue(a and b and a != b)
        self.assertEqual(self.got("t_allocs"), 0)   # was a third 424 KB
        self.L.bigbuf_put(a); self.L.bigbuf_put(b)
        self.assertEqual(self.L.bigbuf_pooled(), 0)   # and no spare left behind

    def test_clip_closed_mid_frame_with_memory_in_pieces(self):
        a, b = self.clip()
        self.set("t_largest", 100 << 10, ctypes.c_size_t)
        self.L.bigbuf_put(a)
        self.assertEqual(self.got("t_wakes"), 0)      # lent: nobody to wake
        self.L.bigbuf_fixed_lend(False)
        self.L.face_closed()
        self.assertFalse(self.L.frames_rebuild())     # the decoder has b
        self.set("t_us", 200_000, ctypes.c_int64)
        self.assertFalse(self.L.frames_rebuild())
        self.assertEqual((self.got("t_compacts"), self.got("t_norooms")), (0, 0))   # nothing thrown away, no "no room"
        self.L.bigbuf_put(b)
        self.assertEqual(self.got("t_wakes"), 1)      # awake at once
        self.assertTrue(self.L.frames_rebuild())
        self.assertEqual(self.got("t_allocs"), 0)

    def test_a_call_right_after_a_clip(self):
        a, b = self.clip()
        self.L.bigbuf_fixed_lend(False)
        self.L.face_closed()
        self.L.bigbuf_put(a); self.L.bigbuf_put(b)    # the call holds the face back: nothing rebuilt yet
        c = self.L.bigbuf_get(STILL, False)           # whatever the call's screens ask for
        self.assertNotIn(c, (a, b))
        self.assertTrue(self.L.frames_rebuild())      # the call over: its own pair, at the first try
        self.assertEqual((self.got("t_compacts"), self.got("t_norooms")), (0, 0))

    def test_a_block_never_given_back_still_makes_room_after_2_s(self):
        a, b = self.clip()
        self.L.bigbuf_put(a)
        self.L.bigbuf_fixed_lend(False)
        self.L.face_closed()
        self.L.frames_rebuild()
        self.set("t_us", 2_100_000, ctypes.c_int64)
        self.assertTrue(self.L.frames_rebuild())
        self.assertEqual(self.got("t_compacts"), 1)

    def test_a_real_alert_in_a_call_or_with_no_lend_asks_the_pool(self):
        self.set("t_talk", True, ctypes.c_bool)       # the face may be talking on home: never stopped for it
        self.assertEqual(self.still()[1], 464)
        self.assertEqual(self.got("t_allocs"), 1)

    def test_a_refused_or_late_lend_falls_back(self):
        self.set("t_lend", False, ctypes.c_bool)
        self.assertEqual(self.still()[1], 464)
        self.assertEqual(self.got("t_allocs"), 1)

    def test_a_late_lend_goes_back(self):
        self.set("t_wait", False, ctypes.c_bool)
        self.assertTrue(self.still()[0])
        self.assertEqual(self.got("t_back"), 1)

    def test_no_still_yet_leaves_the_face_alone(self):
        self.set("t_got", False, ctypes.c_bool)
        self.assertIsNone(self.still()[0])
        self.assertEqual((self.got("t_back"), self.got("t_whole"), self.got("t_allocs")), (0, 0, 0))


class Wired(unittest.TestCase):
    def test_a_stopped_clips_decode_stops(self):
        c = src("camplay.c")
        loop = fn(c, "static bool decode_locked(const uint8_t *in, int len, uint16_t *px, int side, int *got_side)\n{")
        self.assertLess(loop.index("if (dec_stale()) { ok = false; break; }"), loop.index("jpeg_dec_process(h, &io)"))
        self.assertIn("decode_ms(s_pj, n, px, side, &fside, &dec, gen)", c)       # the player's card frames
        self.assertEqual(c.count("&dec, 0)"), 3)   # never the worker's: a failed decode there asks the Mac
        step = fn(c, "static int player_step(void)")
        self.assertIn("if (stale) bigbuf_put(px);", step)

    def test_a_call_after_a_clip(self):
        # the face held back by a call: its blocks are free, unlent, and nobody else's (test_arena_reserve); when the
        # call ends the same wait takes them
        s = src("sprites.c")
        self.assertIn("if (face_back_held()) { vTaskDelay(pdMS_TO_TICKS(30)); continue; }", s)
        self.assertIn("bigbuf_fixed_on_back(sprites_poke);", s)

    def test_the_glyph_cache_never_sits_mid_memory(self):
        self.assertIn("static void *gc_psram(size_t n) { return psram_top_alloc(n); }", src("glyph_cache.c"))

    def test_a_dropped_alert_gives_the_block_back_now(self):
        c = src("cam_alert.c")
        self.assertEqual(c.count("s_wait.set = false; room_drop();"), 2)
        self.assertIn("if (s_room_one) s_room_at = now_ms() - ROOM_HOLD_MS - 1;", c)


if __name__ == "__main__":
    unittest.main()
