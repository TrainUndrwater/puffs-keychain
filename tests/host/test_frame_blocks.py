"""Two frame blocks taken once at boot, for good (26 Dec 8:35 AM: after a clip the face came back leaving a 280 KB
hole, and the next alert played at 352 px; a single kept block made it worse, 9:36). The face's two frames on home,
the player's pair when a clip or Gallery's moving drawing shows. bigbuf.c built on the Mac with stand-ins for the heap."""
import ctypes
import os
import pathlib
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
STUBS = {
    "esp_heap_caps.h": "#pragma once\n#include <stdlib.h>\n#define MALLOC_CAP_SPIRAM 1\n"
                       "extern int t_allocs;\n"
                       "static inline void *heap_caps_aligned_alloc(size_t a, size_t n, int c) { (void)c; t_allocs++; return aligned_alloc(a, (n + a - 1) / a * a); }\n"
                       "static inline void heap_caps_free(void *p) { free(p); }\n"
                       "extern size_t t_free, t_largest;\n"
                       "static inline size_t heap_caps_get_free_size(int c) { (void)c; return t_free; }\n"
                       "static inline size_t heap_caps_get_largest_free_block(int c) { (void)c; return t_largest; }\n",
    "esp_timer.h": "#pragma once\n#include <stdint.h>\nstatic inline int64_t esp_timer_get_time(void) { return 0; }\n",
    "sys/lock.h": "#pragma once\ntypedef int _lock_t;\nstatic inline void _lock_acquire(_lock_t *l) { (void)l; }\n"
                  "static inline void _lock_release(_lock_t *l) { (void)l; }\n",
}
GLUE = "#include <stddef.h>\nsize_t t_free = 300 * 1024, t_largest = 280 * 1024;\nint t_allocs;\nvoid use_log(const char *fmt, ...) { (void)fmt; }\n"   # bigbuf.c's freed-by line (28 Dec)
FACE = 466 * 466 * 2
WIDE = 466 * 320 * 2
CLIP = 464 * 464 * 2 + 16


class FrameBlocks(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = tempfile.TemporaryDirectory()
        for name, text in STUBS.items():
            p = pathlib.Path(cls.d.name, "inc", name)
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text(text)
        glue = pathlib.Path(cls.d.name, "glue.c")
        glue.write_text(GLUE)
        so = os.path.join(cls.d.name, "bb.so")
        subprocess.run(["cc", "-shared", "-fPIC", "-O0", "-I", os.path.join(cls.d.name, "inc"), "-I", str(FW),
                        str(FW / "bigbuf.c"), str(FW / "bigbuf_logic.c"), str(glue), "-o", so], check=True)
        cls.bb = ctypes.CDLL(so)
        for f, r, a in (("bigbuf_get", ctypes.c_void_p, [ctypes.c_size_t, ctypes.c_bool]),
                        ("bigbuf_put", None, [ctypes.c_void_p]), ("bigbuf_drop", None, [ctypes.c_void_p]),
                        ("bigbuf_trim_all", None, []), ("bigbuf_fixed_free", ctypes.c_int, []),
                        ("bigbuf_fixed_init", None, []),
                        ("bigbuf_room", None, [ctypes.POINTER(ctypes.c_size_t), ctypes.POINTER(ctypes.c_size_t)])):
            getattr(cls.bb, f).restype = r
            getattr(cls.bb, f).argtypes = a
        cls.bb.bigbuf_fixed_init()

    @classmethod
    def tearDownClass(cls):
        cls.d.cleanup()

    def allocs(self):
        return ctypes.c_int.in_dll(self.bb, "t_allocs").value

    def test_face_then_clip_then_face_five_times_the_same_two_blocks_nothing_allocated(self):
        face = [self.bb.bigbuf_get(FACE, True) for _ in range(2)]
        self.assertEqual(self.bb.bigbuf_fixed_free(), 0)
        n0 = self.allocs()
        for _ in range(5):   # alert, face back, alert (coordinator, 26 Dec 9:53 AM)
            for p in face:
                self.bb.bigbuf_put(p)   # player mode: the face lets go
            self.bb.bigbuf_trim_all()   # (the pool's trim never frees them)
            f, l = ctypes.c_size_t(), ctypes.c_size_t()
            self.bb.bigbuf_room(ctypes.byref(f), ctypes.byref(l))
            self.assertGreaterEqual(l.value, CLIP)   # the heap's own largest is 280 KB
            self.assertGreaterEqual(f.value, 2 * CLIP)
            pair = [self.bb.bigbuf_get(CLIP, False) for _ in range(2)]
            self.assertEqual(sorted(pair), sorted(face))
            for p in pair:
                self.bb.bigbuf_drop(p)   # dropped: still given back, never freed
            face = [self.bb.bigbuf_get(FACE, True) for _ in range(2)]
        self.assertEqual(self.allocs(), n0)   # nothing new allocated, so nothing lands between
        for p in face:
            self.bb.bigbuf_put(p)
        self.assertEqual(self.bb.bigbuf_fixed_free(), 2)

    def test_a_wide_face_fits_a_block_and_a_third_picture_goes_to_the_heap(self):
        a, b = self.bb.bigbuf_get(WIDE, False), self.bb.bigbuf_get(WIDE, False)
        c = self.bb.bigbuf_get(CLIP, False)
        self.assertTrue(a and b and c and c not in (a, b))
        self.bb.bigbuf_drop(c)
        self.bb.bigbuf_put(a)
        self.bb.bigbuf_put(b)
        self.assertEqual(self.bb.bigbuf_fixed_free(), 2)

    def test_small_asks_never_take_one(self):
        p = self.bb.bigbuf_get(128 * 1024, False)
        self.assertEqual(self.bb.bigbuf_fixed_free(), 2)
        self.bb.bigbuf_put(p)


class Wired(unittest.TestCase):
    def test_taken_at_boot_before_the_face(self):
        main = (FW / "main.c").read_text()
        self.assertLess(main.index("bigbuf_fixed_init();"), main.index("    avatar_init();"))
        self.assertIn('mem_map("after boot")', main)

    def test_gallery_hands_its_still_to_the_player_and_takes_the_last_frame_back(self):
        g = (FW / "gallery.c").read_text()
        self.assertIn("else { camplay_adopt(s_full); s_full_lent = true; }", g)
        self.assertIn("if (camplay_unadopt() != s_full)", g)
        stop = g[g.index("static void anim_stop(void)"):][:900]
        self.assertIn("uint16_t *f = camplay_take_frame(s_vimg, &side);", stop)
        self.assertIn("s_full = f;", stop)
        self.assertIn("s_gbuf = bigbuf_get_if_room(466 * 466 * 2, PSRAM_ROOM_SPARE);", g)   # only with room (27 Dec 16:56)
        self.assertIn("uint16_t *px = bigbuf_get((size_t)side * side * 2, false);", g)
        for gone in ("heap_caps_free(s_full)", "heap_caps_free(s_gbuf)", "heap_caps_free(old)", "heap_caps_free(s_nb[k])"):
            self.assertNotIn(gone, g)   # a heap_caps_free of a frame block would lose it for good

    def test_the_map_names_the_blocks(self):
        m = (FW / "mem_note.c").read_text()
        self.assertIn("heap_caps_walk(MALLOC_CAP_SPIRAM, walk_cb, &m);", m)
        self.assertIn("frame blocks free %d", m)

    def test_the_clip_jpeg_is_taken_per_clip(self):
        # 27 Dec: no longer kept from boot; from PSRAM's top at a clip, freed after the idle minute (test_mem_batch2)
        self.assertNotIn("camplay_jpg_keep", (FW / "main.c").read_text())
        c = (FW / "camplay.c").read_text()
        self.assertIn("bigbuf_put(s_jpg); s_jpg = NULL;", c)

    def test_every_clip_says_its_frames_shown(self):
        c = (FW / "camplay.c").read_text()
        log = c[c.index("static void clip_log(void)"):][:500]
        self.assertIn("if ((!s.on && !s.shown) || s.still || s.side < CAM_STILL_PX) return;", log)
        self.assertNotIn("if (!s.img ||", log)   # deleted_cb clears s.img before release
        self.assertLess(c.index("static void clip_log(void)"), c.index("static void deleted_cb"))
        g = (FW / "gallery.c").read_text()
        self.assertNotIn('"plays its frames"', g)   # said before anything moved (9:36: 0 frames shown)

    def test_gallery_frees_alerts_made_ahead_picture_before_a_drawing(self):
        # 26 Dec 10:15: the first open after boot ran PSRAM dry (largest 49 KB): Alerts' warm picture held ~434 KB
        g = (FW / "gallery.c").read_text()
        i = g.index("watch_warm_free();")
        self.assertLess(i, g.index("int gw = 0;"))
        self.assertLess(g.index('mem_map("drawing starts");'), g.index("camplay_start(s_vimg, clip, CAMPLAY_FULL"))

    def test_the_map_comes_in_pieces_short_enough_for_use_log(self):
        m = (FW / "mem_note.c").read_text()
        self.assertIn('use_log("psram map %s %d:%.*s"', m)
        self.assertIn("#define MEM_MAP_PIECE 90", (FW / "mem_note.h").read_text())


if __name__ == "__main__":
    unittest.main()
