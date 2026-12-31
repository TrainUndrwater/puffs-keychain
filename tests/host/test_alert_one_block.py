"""27 Dec, after alert-pic (906decc7): a camera alert's still made room by letting both of the face's frame blocks go,
so home went blank ~1 s before the player covered it. Now, when only the picture's block is missing, the face stops on
the frame it shows and lends only its OTHER frame block (a 464 px still, 430,608 bytes, fits one 434,328-byte block);
when that can't be (one shared buffer, a small face's plain block, nothing shown yet) it's the whole room as before.
And the 9th case: Puffs' own Google picture (nest.c, "nest: no room" with the Mac down) makes the same room."""
import ctypes, pathlib, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
BB_SIZE = 466 * 466 * 2 + 16
STILL = 464 * 464 * 2 + 16


def body(src, head):
    s = src[src.index(head):]
    return s[:s.index("\n}\n")]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(d / "lend.so"), str(FW / "sprites_lend.c")], check=True)
        subprocess.run(["cc", "-shared", "-fPIC", "-I", str(FW), "-o", str(d / "bb.so"), str(FW / "bigbuf_logic.c")], check=True)
        cls.l = ctypes.CDLL(str(d / "lend.so"))
        cls.l.spr_one_ok.restype = ctypes.c_bool
        cls.l.spr_one_ok.argtypes = [ctypes.c_bool, ctypes.c_size_t, ctypes.c_size_t]
        cls.b = ctypes.CDLL(str(d / "bb.so"))
        cls.b.bigpool_get.restype = ctypes.c_void_p
        cls.b.bigpool_get.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_int64]
        cls.b.bigpool_put.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int64]
        cls.b.bigpool_cap.restype = ctypes.c_size_t
        cls.b.bigpool_cap.argtypes = [ctypes.c_void_p, ctypes.c_void_p]

    def test_size_check(self):
        ok = self.l.spr_one_ok
        self.assertLessEqual(STILL, BB_SIZE)               # the picture fits one frame block
        self.assertTrue(ok(True, BB_SIZE, STILL))         # a frame block (466 px or a wide face's: both BB_SIZE)
        self.assertFalse(ok(False, BB_SIZE, STILL))       # one buffer serving both: nothing to lend
        self.assertFalse(ok(True, 0, STILL))              # a small face's plain block (352 px: under BB_MIN)
        self.assertFalse(ok(True, 466 * 320 * 2, STILL))  # a block that size only
        self.assertFalse(ok(True, BB_SIZE, 0))

    def test_the_one_not_on_screen(self):
        self.assertEqual([self.l.spr_one_slot(s) for s in (-1, 0, 1)], [-1, 1, 0])

    def test_cap_of_a_pool_block(self):
        AL = ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_size_t)
        FR = ctypes.CFUNCTYPE(None, ctypes.c_void_p)
        nxt = [0x1000]

        def al(n):
            a = nxt[0]; nxt[0] += n + 0x100; return a
        keep = (AL(al), FR(lambda p: None))
        pool = ctypes.create_string_buffer(1024)
        self.b.bigpool_init(pool, *keep)
        face = self.b.bigpool_get(pool, 466 * 466 * 2, 0)
        wide = self.b.bigpool_get(pool, 466 * 320 * 2, 0)   # 136 KB under a frame: its own size
        self.assertEqual(self.b.bigpool_cap(pool, face), BB_SIZE)
        self.assertEqual(self.b.bigpool_cap(pool, wide), 466 * 320 * 2)
        self.assertEqual(self.b.bigpool_cap(pool, 0x42), 0)   # not one of ours
        self.b.bigpool_put(pool, face, 0)
        self.assertEqual(self.b.bigpool_get(pool, STILL, 1), face)   # the lent block is the still's


class Source(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.sp = (FW / "sprites.c").read_text()
        cls.ca = (FW / "cam_alert.c").read_text()
        cls.w = (FW / "watch.c").read_text()
        cls.n = (FW / "nest.c").read_text()
        cls.bb = (FW / "bigbuf.c").read_text()

    def test_frame_block_cap(self):
        self.assertIn("bigfix_of(&s_fx, p) >= 0 ? BB_SIZE : bigpool_cap(&s_pool, p)", self.bb)
        self.assertIn('_Static_assert(STILL_FULL_BYTES <= BB_SIZE', self.w)

    def test_face_lends_the_other_and_holds_its_frame(self):
        s = self.sp
        lend = s[s.index("// ---- a camera alert's still (27 Dec)"):s.index("if (s_resize_w && !pre_f)")]
        self.assertIn("int other = spr_one_slot(s_live_slot);", lend)
        self.assertIn("spr_one_ok(two, two ? bigbuf_cap(s_buf[other]) : 0, s_one_need)", lend)
        self.assertIn("s_one_no = true;", lend)                      # can't: the caller makes the whole room
        self.assertIn("bigbuf_put(s_buf[other]);", lend)
        self.assertLess(lend.index("s_dsc[other].data = NULL;"), lend.index("bigbuf_put(s_buf[other]);"))   # LVGL off it first
        self.assertIn("if (s_one_req || s_rel_req || face_back_held() || face_back_waits()) { ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(30)); continue; }", lend)   # no frames read meanwhile (nor under a call's Messages, 28 Dec)
        self.assertIn("spans_full(s_one_slot);", lend)              # the block back holds the still's pixels
        self.assertIn("b = s_buf[s_one_slot ^ 1];", lend)            # past 2 s, one buffer for both (as frames_rebuild)
        # before the re-size and the frame reads: nothing draws into the lent slot
        self.assertLess(s.index("// ---- a camera alert's still (27 Dec)"), s.index("ok = vplay_frame(vid, (uint16_t *)s_buf[slot]"))
        rel = s[s.index("if ((s_rel_req || wd_release) && !s_rel_gone) {"):s.index("if (s_rel_gone) {")]
        self.assertIn("s_one_gone = s_one_req = false;", rel)        # the whole release takes over a lend

    def test_lend_api(self):
        f = body(self.sp, "bool sprites_lend_one(bool on, size_t need)")
        self.assertIn("s_rel_req || s_rel_gone || !s_active || s_guest_img || s_live_slot < 0", f)
        self.assertIn("int sprites_one_state(void) { return s_one_gone ? 1 : s_one_no ? -1 : 0; }", self.sp)

    def test_cam_alert_room_one(self):
        c = self.ca
        pm = body(c, "static void player_mode(bool on)")
        self.assertLess(pm.index("if (!on) room_one_end();"), pm.index("if (on == s_player_mode) return;"))   # given back even off player mode
        self.assertLess(pm.index("arena_lend(SPR_LEND_CAMERA, true);"), pm.index("room_one_end();   // (after"))
        f = body(c, "bool cam_alert_make_room_still(size_t need)")
        self.assertIn("bool one = room_one(need);", f)
        self.assertIn("arena_lend_one(true, need)", body(c, "static bool room_one(size_t need)"))
        self.assertIn("player_mode(true);", f)                       # can't: the whole room
        fa = body(c, "static void free_all(")
        self.assertIn("if (!s_room_held) player_mode(false);", fa)   # a player gone before it landed gives it back

    def test_watch_uses_one_block_only_when_the_jpeg_is_in_hand(self):
        s = body(self.w, "static uint16_t *camera_still(")
        rnd = s[s.index("if (round) {"):s.index("room = true;")]
        self.assertIn("if (jpg) one = cam_alert_make_room_still(STILL_FULL_BYTES);", rnd)
        self.assertIn("else cam_alert_make_room(true);", rnd)
        self.assertIn("if (!still_room_wait(one) && one) {", rnd)      # refused or late: the whole room
        self.assertIn("px = still_px(side != NULL, one, &full);", s)
        self.assertIn("(lent || camplay_fits(bb_free, bb_largest, CAM_ALERT_PX, 1))", body(self.w, "static uint16_t *still_px("))
        self.assertIn("sprites_one_state()", body(self.w, "static bool still_room_wait("))

    def test_nest_makes_room(self):
        n = self.n
        p = body(n, "static bool picture(const char *id")
        self.assertIn("bool made = !room(false, false);", p)
        self.assertIn("if (made && !make_room()) { room_done(false); return false; }", p)
        self.assertIn("if (made) room_done(saved);", p)
        mr = body(n, "static bool make_room(void)")
        self.assertIn("cam_alert_make_room_long(true);", mr)
        self.assertIn("sprites_frames_released()", mr)
        self.assertIn("NEST_ROOM_WAIT_MS", mr)
        self.assertIn("bigbuf_trim_all();", mr)
        self.assertIn("room(true, true)", mr)
        rd = body(n, "static void room_done(bool kept)")
        self.assertIn("cam_alert_make_room_long(false);", rd)
        self.assertIn("if (!kept) cam_alert_make_room(false);", rd)
        self.assertNotIn("if (!room()) return false;", n)
        # held through the live view, the 5 s rule after
        self.assertIn("s_room_held && !s_room_long && !s_root", self.ca)


if __name__ == "__main__":
    unittest.main()
