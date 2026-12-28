"""27 Dec: de8f9f7 turned every install down, "no memory", so it couldn't be replaced over Wi-Fi. An install taken now
makes room first (what's open, the face's frames and read-ahead, the bar's glass copy, Alerts' picture, the call's kept
buffers, the last-resort block), takes the biggest pieces the room allows (256 KB down to 4 KB), and with none even
then restarts once and takes the offer right after boot. And "push now" (tools/puffs_ota.py --now): taken though
touched a moment ago, never in a call, a recording, a camera clip or on low battery."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
MIN = 60000
KB = 1024


def body(src, head):
    s = src[src.index(head):]
    return s[:s.index("\n}\n")]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = Path(tempfile.mkdtemp()) / "room.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "ota_space_logic.c"),
                        str(FW / "ota_inuse_logic.c")], check=True)
        L = cls.L = ctypes.CDLL(str(so))
        L.ota_refuse.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_bool, ctypes.c_int64] + [ctypes.c_bool] * 6
        L.ota_refuse.restype = ctypes.c_char_p
        L.ota_take_room_all.argtypes = [ctypes.c_bool, ctypes.c_bool, ctypes.c_int64]
        L.ota_take_room_all.restype = ctypes.c_bool
        L.ota_restart_for_room.argtypes = [ctypes.c_bool] * 3
        L.ota_restart_for_room.restype = ctypes.c_bool
        cls.GET = ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_size_t)
        cls.DROP = ctypes.CFUNCTYPE(None, ctypes.c_void_p)

    def take(self, largest, count=99):
        """PSRAM with `count` free blocks of `largest` bytes: what the ladder takes."""
        left = [count]
        live = {}

        def get(n):
            if n > largest or left[0] <= 0:
                return None
            left[0] -= 1
            b = ctypes.create_string_buffer(1)
            live[ctypes.addressof(b)] = b
            return ctypes.addressof(b)

        def drop(p):
            if p in live:
                del live[p]
                left[0] += 1

        g, d = self.GET(get), self.DROP(drop)
        a, b = ctypes.c_void_p(), ctypes.c_void_p()
        n = self.L.ota_take_pieces(g, d, ctypes.byref(a), ctypes.byref(b))
        return n, bool(a.value), bool(b.value), len(live)

    def test_ladder(self):
        self.assertEqual([self.L.ota_piece_size(i) for i in range(8)],
                         [256 * KB, 128 * KB, 64 * KB, 32 * KB, 16 * KB, 8 * KB, 4 * KB, 0])

    def test_pieces_the_room_allows(self):
        self.assertEqual(self.take(300 * KB)[:1], (256 * KB,))
        n, a, b, held = self.take(300 * KB)
        self.assertTrue(b)                                     # two: overlapped
        self.assertEqual(self.take(300 * KB, count=1)[0], 128 * KB)   # one 256 alone: two smaller (one here)
        self.assertEqual(self.take(200 * KB)[0], 128 * KB)
        self.assertEqual(self.take(70 * KB)[0], 64 * KB)
        self.assertEqual(self.take(15 * KB)[0], 8 * KB)       # 27 Dec: PSRAM largest 15 KB still installs
        n, a, b, held = self.take(5 * KB, count=1)
        self.assertEqual((n, b, held), (4 * KB, False, 1))     # one 4 KB piece
        n, a, b, held = self.take(4 * KB)                      # (each piece + 1 byte: 4 KB won't do)
        self.assertEqual((n, held), (0, 0))

    def refuse(self, push, idle=10 * MIN, awake=False, music=False, live=False, talk=False, clip=False, rec=False):
        b = ctypes.create_string_buffer(48)
        r = self.L.ota_refuse(b, 48, push, idle, awake, music, live, talk, clip, rec)
        return r.decode() if r else None

    def test_no_two_minute_wait_for_any_install(self):
        # 27 Dec: no wait after a touch for any install, ours included
        self.assertIsNone(self.refuse(False, idle=5000))
        self.assertIsNone(self.refuse(False, awake=True, music=True))
        self.assertIsNone(self.refuse(False))
        self.assertEqual(self.refuse(False, rec=True), "in use: talking or recording")
        self.assertEqual(self.refuse(False, live=True), "in use: a call")
        self.assertEqual(self.refuse(False, clip=True), "in use: a camera clip playing")
        self.assertEqual(self.refuse(False, idle=100), "in use: a finger down")
        self.assertEqual(self.refuse(True, idle=100), "in use: a finger down")

    def test_push_now(self):
        self.assertIsNone(self.refuse(True, idle=1000, awake=True, music=True))   # touched a moment ago, Music open
        self.assertEqual(self.refuse(True, live=True), "in use: a call")
        self.assertEqual(self.refuse(True, talk=True), "in use: talking or recording")
        self.assertEqual(self.refuse(True, rec=True), "in use: talking or recording")
        self.assertEqual(self.refuse(True, clip=True), "in use: a camera clip playing")

    def test_room_and_restart(self):
        self.assertTrue(self.L.ota_take_room_all(True, True, 0))
        self.assertTrue(self.L.ota_take_room_all(False, True, 3 * MIN))
        self.assertTrue(self.L.ota_take_room_all(False, False, 0))
        self.assertFalse(self.L.ota_take_room_all(False, True, 1000))
        self.assertTrue(self.L.ota_restart_for_room(False, False, False))
        self.assertFalse(self.L.ota_restart_for_room(True, False, False))    # a piece: no restart
        self.assertFalse(self.L.ota_restart_for_room(False, True, False))    # once per build
        self.assertFalse(self.L.ota_restart_for_room(False, False, True))    # never in a call or a recording


class Firmware(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.o = (FW / "ota.c").read_text()

    def test_room_first_then_pieces_then_restart(self):
        pull = body(self.o, "static void pull_task(void *arg)")
        # 28 Dec: free PSRAM, the room (all), a still, smaller pieces, the borrow: ota_face_take (test_ota_face.py)
        self.assertIn("static void make_room_if_all(void) { if (s_still_all) make_room(); }", self.o)
        i_room = pull.index("s_still_all = all;")
        i_borrow = pull.index("chunk = ota_face_take(&ops, &buf, &buf2, &path, &lent, &borrowed);")
        i_take = pull.index("take_bufs(&buf, &buf2, &chunk);")
        i_restart = pull.index("ota_restart_for_room(false, !strcmp(s_take_after, s_offer)")
        self.assertLess(i_room, i_borrow)
        self.assertLess(i_borrow, i_take)
        self.assertLess(i_take, i_restart)
        self.assertIn("s_take.magic = OTA_TAKE_MAGIC;", pull)
        r = pull[pull.index("if (why && restart_room) {"):]
        r = r[:r.index("\n    }\n")]
        self.assertIn('report("retrying", "no memory: restarting once, taken right after boot", ms);', r)
        self.assertIn("s_restart = true;", r)
        self.assertLess(pull.index("give_frames_back(borrowed);"), pull.index("if (why && restart_room) {"))
        mr = body(self.o, "static void make_room(void)")
        for step in ("s_close = 3;", "ui_frost_drop_copies();", "watch_warm_free();", "live_keep_free();",
                     "mem_rescue_give();", "bigbuf_trim_all();"):
            self.assertIn(step, mr)
        self.assertIn("bsp_display_lock(2000) == ESP_OK", mr)
        tb = body(self.o, "static void take_bufs(")
        self.assertIn("ota_take_pieces(piece_get, bigbuf_drop, buf, buf2);", tb)
        self.assertIn("static void *piece_get(size_t n) { return bigbuf_get(n, false); }", self.o)
        bf = body(self.o, "static bool borrow_frames(bool all)")
        self.assertIn("!(all && bigbuf_fixed_free() < 2)", bf)

    def test_flag_survives_the_restart(self):
        self.assertIn("static RTC_NOINIT_ATTR ota_take_t s_take;", self.o)
        self.assertIn('#include "esp_attr.h"', self.o)
        boot = body(self.o, "void ota_boot_check(void)")
        self.assertIn("if (s_take.magic == OTA_TAKE_MAGIC) {", boot)
        self.assertIn("s_take.magic = 0;   // once", boot)
        off = body(self.o, "void ota_offer(long size, const char *sha, bool now)")
        self.assertIn("bool push = now || !strcmp(sha, s_take_after);", off)
        self.assertIn("ota_refuse(busy, sizeof(busy), push, app_idle_ms(), app_screen_awake(), app && !strcmp(app, \"Music\"), live_busy(),", off)
        self.assertIn("talk_busy(), camplay_busy(), audio_note_active()))", off)
        self.assertLess(off.index("p.percent < OTA_MIN_BATTERY"), off.index("bool push ="))   # the battery limit holds
        self.assertIn("s_push = push;", off)

    def test_offer_carries_now(self):
        m = (FW / "mac_status.c").read_text()
        self.assertIn('ota_offer((long)osz->valuedouble, osha->valuestring, cJSON_IsTrue(cJSON_GetObjectItem(ota, "now")));', m)
        self.assertIn("else ota_offer(0, NULL, false);", m)
        main = (FW / "main.c").read_text()
        self.assertIn("bool resting = talk == TALK_IDLE && (s_screen != SCREEN_AWAKE || ota_close_any());", main)
        self.assertIn("bool ota_close_any(void) { return s_close == 3; }", self.o)

    def test_the_reserve_waits_and_the_call_lets_go(self):
        r = (FW / "mem_rescue.c").read_text()
        self.assertIn("failed || live_busy() || ota_pulling()", r)   # (test_mem_giveback.py: 30 s calm)
        self.assertIn('#include "ota.h"', r)
        lv = (FW / "live.c").read_text()
        kf = body(lv, "bool live_keep_free(void)")
        self.assertIn("if (atomic_exchange(&s_busy, true)) return false;", kf)   # never in a call
        for b in ("heap_caps_free(sdp_keep);", "heap_caps_free(ring_keep);", "heap_caps_free(early_keep);"):
            self.assertIn(b, kf)
        self.assertIn("bool live_keep_free(void);", (FW / "live.h").read_text())
        self.assertIn("static inline bool live_keep_free(void) { return false; }", (FW / "live.h").read_text())
        self.assertIn('"ota_space_logic.c"', (FW / "CMakeLists.txt").read_text())


if __name__ == "__main__":
    unittest.main()
