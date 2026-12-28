"""the ~430 KB blocks (the face's frames and fade, a camera clip's
buffers, the Alerts picture) are handed on as they are (bigbuf), not freed and allocated again. PSRAM largest went
832 -> 424 KB at midnight when the Alerts picture was remade, and 296 KB after a camera clip."""
import ctypes, pathlib, re, subprocess, sys, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
FRAME = 466 * 466 * 2 + 16


class Pool(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "bb.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-I", str(FW), "-o", str(so), str(FW / "bigbuf_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.bigpool_get.restype = ctypes.c_void_p
        cls.lib.bigpool_get.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_int64]
        cls.lib.bigpool_put.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int64]
        cls.lib.bigpool_drop.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
        cls.lib.bigpool_trim.argtypes = [ctypes.c_void_p, ctypes.c_int64, ctypes.c_int]
        cls.lib.bigpool_pooled_bytes.restype = ctypes.c_size_t
        cls.lib.bigpool_pooled_bytes.argtypes = [ctypes.c_void_p]
        cls.lib.bigpool_room.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_size_t,
                                    ctypes.POINTER(ctypes.c_size_t), ctypes.POINTER(ctypes.c_size_t)]

    def setUp(self):
        self.allocs, self.frees = [], []
        AL = ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_size_t)
        FR = ctypes.CFUNCTYPE(None, ctypes.c_void_p)
        self.next = [0x1000]

        def al(n):
            a = self.next[0]; self.next[0] += n + 0x100
            self.allocs.append((a, n)); return a

        def fr(p):
            self.frees.append(p)
        self._al, self._fr = AL(al), FR(fr)   # kept alive
        self.pool = ctypes.create_string_buffer(1024)
        self.lib.bigpool_init(self.pool, self._al, self._fr)

    def get(self, n, t=0): return self.lib.bigpool_get(self.pool, n, t)
    def put(self, p, t=0): return self.lib.bigpool_put(self.pool, p, t)

    def test_face_frame_goes_to_the_clip_and_back(self):
        f1, f2 = self.get(466 * 466 * 2), self.get(466 * 466 * 2)
        self.assertEqual([n for _, n in self.allocs], [FRAME, FRAME])   # a whole frame, so a clip fits it later
        self.put(f1); self.put(f2)
        a, b = self.get(464 * 464 * 2 + 16), self.get(464 * 464 * 2 + 16)   # the clip's pair: the same blocks
        self.assertEqual({a, b}, {f1, f2})
        self.put(a); self.put(b)
        self.assertEqual({self.get(466 * 466 * 2), self.get(466 * 466 * 2)}, {f1, f2})   # the face's again
        self.assertEqual(len(self.allocs), 2)
        self.assertEqual(self.frees, [])

    def test_small_and_odd_sizes_are_plain(self):
        p = self.get(100 * 1024)
        self.assertEqual(self.allocs[-1][1], 100 * 1024)
        self.assertEqual(self.put(p), 0)   # not ours: freed
        self.assertEqual(self.frees, [p])
        q = self.get(466 * 320 * 2)        # a wide face: its own size, not a whole frame
        self.assertEqual(self.allocs[-1][1], 466 * 320 * 2)

    def test_a_wide_face_takes_a_clip_block_back(self):
        # a wide face (466x320) after a clip; lent the big block (136 KB unused while
        # held) the largest block stays up: model, 10 rounds with a midnight remake and a drawing: 901 KB vs 609
        f = self.get(466 * 466 * 2)
        self.put(f)
        self.assertEqual(self.get(466 * 320 * 2), f)
        self.assertEqual(self.frees, [])

    def test_a_block_far_too_big_for_the_ask_goes_first(self):
        f = self.get(466 * 466 * 2)
        self.put(f)
        w = self.get(300 * 1024)           # 124 KB smaller: lent
        self.assertEqual(w, f)
        self.put(w)
        q = self.get(262 * 1024)           # 172 KB smaller: past the lending, the big one is freed first
        self.assertEqual(self.frees, [f])
        self.assertNotEqual(q, f)

    def test_unclaimed_blocks_freed_after_hold(self):
        f = self.get(466 * 466 * 2)
        self.put(f, 1000)
        self.assertEqual(self.lib.bigpool_trim(self.pool, 3999, 3000), 0)
        self.assertEqual(self.lib.bigpool_pooled_bytes(self.pool), FRAME)
        self.assertEqual(self.lib.bigpool_trim(self.pool, 4000, 3000), 1)
        self.assertEqual(self.frees, [f])
        self.assertEqual(self.lib.bigpool_pooled_bytes(self.pool), 0)

    def test_drop_and_double_put(self):
        f = self.get(466 * 466 * 2)
        self.assertEqual(self.put(f), 1)
        self.assertEqual(self.put(f), 1)   # twice: still one block in the pool
        self.lib.bigpool_drop(self.pool, f)
        self.assertEqual(self.frees, [f])
        g = self.get(466 * 466 * 2)        # nothing stale handed out
        self.assertNotEqual(g, f)

    def test_room_counts_pooled_blocks(self):
        f = self.get(466 * 466 * 2)
        self.put(f)
        fr, lg = ctypes.c_size_t(), ctypes.c_size_t()
        self.lib.bigpool_room(self.pool, 500 * 1024, 300 * 1024, ctypes.byref(fr), ctypes.byref(lg))
        self.assertEqual((fr.value, lg.value), (500 * 1024 + FRAME, FRAME))


class Wired(unittest.TestCase):
    """Every way such a block is let go goes through the pool: a heap_caps_free of a pooled block would leave the
    pool handing out freed memory."""
    def src(self, f): return (FW / f).read_text()

    def test_sprites(self):
        s = self.src("sprites.c")
        self.assertNotIn("heap_caps_free(s_buf", s)
        self.assertNotIn("heap_caps_free(fade_from", s)
        self.assertIn("bigbuf_face_get((size_t)s_w * s_h * 2, true, pool_ok)", s)
        self.assertIn("fade_from = bigbuf_get_if_room(", s)
        self.assertNotIn("bigbuf_put(fade_from)", s)   # freed outright after a fade: an app opened just after a wake wants the room
        self.assertIn("bigbuf_trim();", s)

    def test_camera_files_free_through_the_pool(self):
        for f in ("camplay.c", "cam_alert.c"):
            s = self.src(f)
            self.assertIsNone(re.search(r"\bheap_caps_free\(", s), f)
        self.assertIn("cam_ask(bytes + 16)", self.src("camplay.c"))   # bigbuf_get_if_room: never a failed ask (28 Dec)
        self.assertIn("bigbuf_room(&free_now, &largest)", self.src("camplay.c"))

    def test_alerts_picture(self):
        s = self.src("watch.c")
        self.assertNotIn("heap_caps_free(s_pull_px)", s)
        self.assertIn("if (s_pull_keep) bigbuf_put(s_pull_px); else bigbuf_drop(s_pull_px);", s)   # held only for a taker
        self.assertIn("s_pull_keep = true;\n    warm_drop();", s)   # the camera player's
        i = s.index("static void warm_fill(void)")
        seg = s[i:i + 2500]
        self.assertLess(seg.index("s_pull_spare = bigbuf_get("), seg.index("list_open(3)"))   # the block before the pieces
        self.assertNotIn("warm_drop_ex(home_free && !busy)", s)   # 27 Dec: a stale kept picture is freed, not made again
        self.assertIn("uint16_t *p = bigbuf_get(STILL_FULL_BYTES, false)", s)   # still_px (alert-pic, 27 Dec; STILL_FULL_BYTES: alert-pic2)
        i = s.index("void watch_warm_free(void)")
        self.assertIn("bigbuf_trim_all();", s[i:i + 300])

    def test_drawing_takes_a_pooled_block(self):
        d = self.src("draw.c")
        self.assertIn("bigbuf_get_pic((size_t)s * s * 2 + 16, false)", d)   # the kept picture block first (26 Dec)
        self.assertIn("if (!waited) watch_warm_free_keep();", d)
        self.assertNotIn("heap_caps_free(px)", d)

    def test_built(self):
        c = self.src("CMakeLists.txt")
        self.assertIn('"bigbuf.c" "bigbuf_logic.c"', c)


class Model(unittest.TestCase):
    def test_christmas_rounds_stay_up(self):
        sys.path.insert(0, str(ROOT / "tools" / "sim"))
        import psram_sim
        r = psram_sim.cycles("bigbuf", slack=160 * 1024)
        self.assertEqual(min(r), r[0])     # never shrinks over 10 rounds, the midnight remake and a drawing
        self.assertGreater(min(r), min(psram_sim.cycles("old")) + 100)

    def test_model_shows_the_gain(self):
        sys.path.insert(0, str(ROOT / "tools" / "sim"))
        import psram_sim
        _, old, _ = psram_sim.camera(False)
        _, new, ok = psram_sim.camera(True)
        self.assertTrue(ok)
        self.assertGreater(new, old + 400 * 1024)
        self.assertGreater(psram_sim.midnight(True)[1], psram_sim.midnight(False)[1] + 200 * 1024)


if __name__ == "__main__":
    unittest.main()
