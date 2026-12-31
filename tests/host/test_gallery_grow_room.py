"""Gallery's full picture is sized after the grow's own picture has gone
Measured 20:55: one 560 KB block, the grow holding 424 KB
of it, "largest 288 KB" -> 352 px (no animation, drags at 4 fps); 464 fitted 100 ms later."""
import ctypes, re, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
KB = 1024
GROW = 466 * 466 * 2


class Side(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = Path(tempfile.mkdtemp()) / "g.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "gallery_logic.c")], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.L.gallery_full_side.argtypes = [ctypes.c_size_t, ctypes.c_size_t]

    def side(self, blocks, grow_held, other=600 * KB):
        """The side chosen with these free blocks (plus `other` KB free in small pieces); the grow, while held, sits in
        the biggest."""
        b = sorted(blocks, reverse=True)
        if grow_held and b and b[0] >= GROW:
            b[0] -= GROW
            b.sort(reverse=True)
        return self.L.gallery_full_side(sum(b) + other, b[0] if b else 0)

    def test_camera_players_rule(self):   # one block for it, 300 KB left after
        L = self.L.gallery_full_side
        self.assertEqual(L(800 * KB, 430 * KB), 464)   # evenings sat at 416-448 KB: was 352 under the old +64 KB rule
        self.assertEqual(L(800 * KB, 415 * KB), 352)   # the block can't hold 464 px (420.5 KB)
        self.assertEqual(L(600 * KB, 430 * KB), 352)   # it fits, but less than 300 KB would be left

    def test_one_block_tonight(self):
        self.assertEqual(self.side([560 * KB], grow_held=True), 352)    # the bug, as measured
        self.assertEqual(self.side([560 * KB], grow_held=False), 464)   # the fix: sized after the grow's picture went

    def test_two_blocks(self):
        self.assertEqual(self.side([832 * KB, 560 * KB], grow_held=True), 464)    # the morning: worked either way
        self.assertEqual(self.side([832 * KB, 560 * KB], grow_held=False), 464)

    def test_no_room(self):
        self.assertEqual(self.side([288 * KB], grow_held=False), 352)   # still opens, at Messages' size
        self.assertEqual(self.side([], grow_held=False), 352)


class Wired(unittest.TestCase):
    G = (FW / "gallery.c").read_text()

    def test_waits_for_the_grow_picture_capped(self):
        w = self.G.index("for (; gw < GALLERY_GROW_WAIT_MS / 20 && s_gbuf; gw++) vTaskDelay(pdMS_TO_TICKS(20));")
        m = self.G.index("int side = gallery_full_side(room_free, big);")   # (a free frame block counted, 26 Dec)
        self.assertLess(w, m)   # measured after the wait, not before
        self.assertIn("#define GALLERY_GROW_WAIT_MS 500", (FW / "gallery_logic.h").read_text())
        self.assertIn("static uint16_t *volatile s_gbuf;", self.G)   # (read by the worker, freed by LVGL)

    def test_grow_frees_before_it_ends(self):
        body = self.G[self.G.index("static void grow_done(lv_anim_t *a)"):]
        self.assertLess(body.index("grow_free();"), body.index("s_growing = false;"))

    def test_said_not_silent(self):
        self.assertIn('use_log("gallery: drawing %u %s (its picture %d px; the player says the size it plays at, and its frames shown at close; PSRAM largest %u KB)"', self.G)

    def test_plays_at_352_not_still_by_rule(self):
        """an animated drawing tapped in Gallery stayed still (open at 352 px: a rule)."""
        self.assertNotIn("stays still (open at", self.G)
        body = self.G[self.G.index("static void anim_start(void)"):]
        body = body[:body.index("\n}\n")]
        self.assertLess(body.index("if (side < CAM_ALERT_PX) camplay_cap_next(side);"), body.index("camplay_start(s_vimg"))
        c = (FW / "camplay.c").read_text()
        self.assertIn("bool one = !pre && cap && camplay_bufs(free_now, largest, side, bufs, true) == 1;", c)
        self.assertIn("b = size == CAMPLAY_STILL || one ? NULL :", c)
        self.assertIn("if (cap > 0 && cap < side) side = cap;", c)

    def test_screen_pass_opens_an_animated_one(self):
        body = self.G[self.G.index("bool gallery_test_open_kind(bool moving)"):]
        body = body[:body.index("\n}\n")]
        self.assertIn("if (s_tile[k] && item_anim(s_tile_id[k]) == moving) { i = k; break; }", body)
        self.assertIn("view_show(i);", body)
        self.assertIn('{ "gallery open", 5000 }', (FW / "screen_pass.c").read_text())

    def test_every_way_out_is_said(self):
        # The screen pass opened drawing 20 twice and no line said whether it played
        a = self.G[self.G.index("static void anim_start(void)"):]
        a = a[:a.index("\n}\n")]
        for why in ('"already playing"', '"no full picture yet"', '"another\'s full picture"', "not started (%s)"):
            self.assertIn(why, a)
        self.assertIn("full picture let go (%s)", self.G)
        self.assertIn('"Gallery not shown"', self.G)
        self.assertIn("thumbnail %s, %s, Gallery %s", self.G)

    def test_screen_pass_opens_inside_the_open_gallery(self):
        # "gallery open" ran after panel_close_now, so it opened in a Gallery just closed
        nav = (FW / "nav.c").read_text()
        g = nav.index('ok = what[8] == \'o\' ? gallery_test_open() : (gallery_test_close(), true);')
        self.assertLess(g, nav.index("    panel_close_now();\n    stop_settle(SHEET_CHAT);"))

    def test_one_260_kb_block_still_plays(self):
        import ctypes, subprocess, tempfile, os
        src = '#include "cam_alert_logic.h"\nint bufs(unsigned long f, unsigned long l, int s, int b, int one) { return camplay_bufs(f, l, s, b, one); }\n'
        with tempfile.TemporaryDirectory() as d:
            c = os.path.join(d, "b.c"); so = os.path.join(d, "b.so")
            open(c, "w").write(src)
            subprocess.run(["cc", "-shared", "-fPIC", "-I", str(FW), c, "-o", so], check=True)
            f = ctypes.CDLL(so).bufs
            f.argtypes = [ctypes.c_ulong, ctypes.c_ulong, ctypes.c_int, ctypes.c_int, ctypes.c_int]
            K = 1024
            self.assertEqual(f(589 * K, 260 * K, 352, 2, 1), 1)    # one 260 KB block: plays from one buffer
            self.assertEqual(f(589 * K, 260 * K, 352, 2, 0), 0)    # a camera clip keeps its own rule
            self.assertEqual(f(1200 * K, 600 * K, 352, 2, 1), 2)   # room for the pair: the pair
            self.assertEqual(f(589 * K, 156 * K, 352, 2, 1), 0)    # no 248 KB block at all: still (said)
        self.assertRegex(self.G, r'gallery: full screen in %d ms \(%d KB, %d px; largest %u KB')


if __name__ == "__main__":
    unittest.main()


class PictureFirst(unittest.TestCase):
    G = (FW / "gallery.c").read_text()

    def test_buffer_before_file_no_leak(self):
        w = self.G[self.G.index("int side = gallery_full_side(room_free, big);"):]
        self.assertLess(w.index("uint16_t *px = bigbuf_get("), w.index("read_all(p, &n, JPEG_MAX)"))
        self.assertIn("uint8_t *jpg = px ? read_all(p, &n, JPEG_MAX) : NULL;", w)
        self.assertIn("bool ok = jpg && camplay_decode_scaled(jpg, n, px, side);", w)
        self.assertIn('!px ? "no room" : !jpg ? (n == READ_NO_ROOM ? "no room for its file" : "no file") : "no decode"', w)
        tail = w[w.index("bool ok = jpg"):w.index("continue;")]
        self.assertIn("bigbuf_put(px);", tail)   # a missing JPEG: the picture goes back, no leak
        n = self.G[self.G.index("static bool nb_next"):] if "static bool nb_next" in self.G else self.G
        self.assertIn("uint8_t *jpg = px ? read_all(p, &n, JPEG_MAX) : NULL;\n        ok = jpg && camplay_decode_scaled(jpg, n, px, side);", self.G)
        self.assertIn("int side = gallery_full_side(heap_caps_get_free_size(MALLOC_CAP_SPIRAM), big) == GALLERY_GLASS ? GALLERY_GLASS : 0;", self.G)
