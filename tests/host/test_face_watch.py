"""27 Dec on de8f9f77: Music opened with Sonos playing took PSRAM from 307 to 30 KB in 4 s (its Recent covers,
the kept JPEGs, the art); Music closed while short, the face got no frame and home stayed blank; the room came back
~20 s later and the face never tried again. Now the face tries every 250 ms, making room (the read-ahead, the pool,
the last-resort block, Alerts' picture, the call's kept buffers, the bar's glass copy), and a watchdog logs why and
reloads it when home is settled with no face for 3 s. The sequence runs here on the face's own timing logic
(face_watch_logic.c); what sprites.c, music.c, nav.c and mem_rescue.c must hold is checked in their source."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"


def rd(n):
    return (FW / n).read_text()


def body(src, head):
    s = src[src.index(head):]
    return s[:s.index("\n}\n")]


class FaceWd(ctypes.Structure):   # face_watch_logic.h face_wd_t
    _fields_ = [("watching", ctypes.c_bool), ("stopped", ctypes.c_bool), ("since_ms", ctypes.c_int64), ("n", ctypes.c_int),
                ("fired_ms", ctypes.c_int64 * 3)]


class Sequence(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = Path(tempfile.mkdtemp()) / "fw.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "face_watch_logic.c")], check=True)
        L = cls.L = ctypes.CDLL(str(so))
        L.face_wd_step.argtypes = [ctypes.POINTER(FaceWd), ctypes.c_bool, ctypes.c_bool, ctypes.c_int64, ctypes.c_int64]
        L.face_wd_step.restype = ctypes.c_int
        L.face_wd_reason.restype = ctypes.c_char_p
        L.face_wd_reason.argtypes = [ctypes.c_bool] * 4

    def test_a_stuck_task_is_said(self):
        """31 Dec: the face's task hung in its own lock and nothing said so. 10 s without a round, awake: one line,
        then every 10 minutes; its return said once; asleep never."""
        class W(ctypes.Structure):
            _fields_ = [("since", ctypes.c_int64), ("said", ctypes.c_int64)]
        f = self.L.face_stuck_step
        f.argtypes = [ctypes.POINTER(W), ctypes.c_bool, ctypes.c_int64, ctypes.c_int64]
        def run(end, last, awake=lambda t: True):   # last(t): its last round
            w = W()
            return [(t, r) for t in range(1000, end, 250) if (r := f(ctypes.byref(w), awake(t), t, last(t)))]
        self.assertEqual(run(3600000, lambda t: t - 1000), [])
        got = run(3600000, lambda t: min(t, 5000))
        self.assertEqual(got[0], (15000, 1))
        self.assertEqual([t for t, _ in got], list(range(15000, 3600000, 600000)))
        self.assertEqual(run(60000, lambda t: t if t < 5000 or t >= 30000 else 5000), [(15000, 1), (30000, 2)])
        self.assertEqual(run(60000, lambda t: 5000, lambda t: False), [])
        self.assertEqual(run(60000, lambda t: 5000 if t < 40100 else t, lambda t: t >= 40000), [])   # woken: from the wake
        self.assertEqual(run(60000, lambda t: 0), [])   # not started

    def run_day(self, music_open=0, music_close=4000, room_back=24000, end=40000, retry=True):
        """Music opens (the face lends its frames), PSRAM drops; Music closes while short; the room comes back later.
        The face tries every FACE_RETRY_MS (retry) or only when the watchdog kicks it. Returns (shown_at, fires)."""
        w = FaceWd()
        shown_at, fires, kick = None, [], False
        for t in range(0, end, 250):
            settled = t >= music_close            # Music over home: not settled (its frames lent)
            room = t >= room_back
            if settled and shown_at is None and (retry or kick) and room:
                shown_at = t                      # the try finds the room: the first frame shows
            kick = False
            last = t if shown_at is not None else 0   # frames every tick once it's back
            if self.L.face_wd_step(ctypes.byref(w), settled, False, t, last):
                fires.append(t)
                kick = True
        return shown_at, fires

    def test_face_back_within_half_a_second_of_room(self):
        shown, fires = self.run_day()
        self.assertIsNotNone(shown)
        self.assertLessEqual(shown - 24000, 500)

    def test_watch_at_three_seconds_then_every_thirty(self):   # (28 Dec: the face watch, test_face_watch_arena.py)
        shown, fires = self.run_day(room_back=80000, end=90000)
        self.assertEqual(fires[0], 4000 + 3000)
        self.assertEqual([b - a for a, b in zip(fires, fires[1:])], [30000] * (len(fires) - 1))
        self.assertTrue(all(f < shown for f in fires))   # quiet once it's back

    def test_watch_alone_still_brings_it_back(self):
        shown, fires = self.run_day(retry=False)          # (a path that never tried again: the 14:42 blank)
        self.assertIsNotNone(shown)
        self.assertEqual(shown, 37250)                    # the tick after the next fire once the room is back (fires 7 s, 37 s)

    def test_not_while_covered_or_shown(self):
        w = FaceWd()
        for t in range(0, 20000, 250):
            self.assertFalse(self.L.face_wd_step(ctypes.byref(w), False, False, t, 0))
        self.assertFalse(w.watching)

    def test_reasons(self):
        r = lambda *a: self.L.face_wd_reason(*a).decode()   # noqa: E731
        self.assertEqual(r(True, True, False, False), "no room for frames")
        self.assertEqual(r(True, False, False, False), "frames lent")
        self.assertEqual(r(False, False, True, False), "file won't open")
        self.assertEqual(r(False, False, False, True), "frames won't read")
        self.assertEqual(r(False, False, False, False), "no frame shown")


class Firmware(unittest.TestCase):
    def test_face_tries_again_and_makes_room(self):
        sp = rd("sprites.c")
        fc = body(sp, "static void frames_compact(void)")
        for step in ("ra_free();", "bigbuf_trim_all();", "mem_rescue_give();", "watch_warm_free();", "live_keep_free();",
                     "ui_frost_drop_copies();"):
            self.assertIn(step, fc)
        self.assertIn("now - s_compact_at < FACE_COMPACT_MS * 1000LL", fc)
        self.assertIn("if (!s_resize_w && !frames_rebuild()) { ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(FACE_RETRY_MS)); continue; }", sp)
        self.assertIn("if (s_rebuilt_show) {   // coming back and its first frame won't read", sp)
        self.assertIn("vTaskDelay(pdMS_TO_TICKS(s_rebuilt_show ? FACE_RETRY_MS : 1000));", sp)
        self.assertIn('#include "face_watch_logic.h"', sp)
        self.assertIn('#include "live.h"', sp)
        self.assertIn('"face_watch_logic.c"', rd("CMakeLists.txt"))

    def test_watchdog_wired(self):
        sp = rd("sprites.c")
        wd = body(sp, "static void face_wd_tick(lv_timer_t *tm)")
        self.assertIn("face_wd_step(&s_wd, eligible, closed, now, s_frame_ms)", wd)
        self.assertIn("face_stuck_look(now);", wd)
        self.assertEqual(sp.count("s_round_ms = esp_timer_get_time() / 1000;"), 1)
        self.assertIn("s_reopen = true;", wd)
        self.assertIn("s_wd_kick = true;", wd)
        for c in ("!s_paused", "!s_hold", "!s_rel_req", "!s_one_req", "!pwrsleep_light_on()", "lv_obj_is_visible(s_img)"):
            self.assertIn(c, wd)   # settled home only: never over an app, a hold or a lend
        self.assertIn("lv_timer_create(face_wd_tick, FACE_RETRY_MS, NULL);", body(sp, "bool sprites_start(lv_obj_t *img)"))
        self.assertIn("s_frame_ms = esp_timer_get_time() / 1000;", body(sp, "static void show_slot(int slot, bool all)"))

    def test_no_fade_without_room(self):   # the 288800 B asks at 14:42:02: the fade's block with both frame blocks in use
        sp = rd("sprites.c")
        self.assertIn("if (!fade_from) fade_from = bigbuf_get_if_room((size_t)s_w * s_h * 2, 64 * 1024);", sp)   # (test_mem_giveback.py)

    def test_pals_preview_falls_back_and_waits(self):   # the 145800 B asks (270 x 270 x 2) at 14:42:27, x6
        nav = rd("nav.c")
        self.assertIn("big_n = k ? PAL_SMALL : (PAL_BIG + PAL_SMALL) / 2;", nav)
        self.assertIn(".w = big_n, .h = big_n, .stride = big_n * 2", nav)
        self.assertIn("int n = k == PAL_STEPS - 1 ? big_n :", nav)
        self.assertIn("s_pal_short_until[job.i] = esp_timer_get_time() + PAL_SHORT_US;", nav)
        pr = body(nav, "static void pal_request(int i)")
        self.assertIn("if (esp_timer_get_time() < s_pal_short_until[i]) return;", pr)
        self.assertIn("s_slot_scale[k] = (int)(n * 256 / (int)d->header.w);", nav)   # a smaller one is shown scaled up

    def test_music_leaves_room(self):   # 307 -> 30 KB in 4 s: Recent covers (92 px, 16928 B), the JPEG ring (96 KB)
        m = rd("music.c")
        self.assertIn("#define MUSIC_PIC_FLOOR (160 * 1024)", m)
        fp = body(m, "static uint16_t *fetch_px(const char *id, const char *size, int n, uint8_t *from_where)")
        self.assertIn("if (n != ART_N && heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < (size_t)bytes + MUSIC_PIC_FLOOR) {", fp)
        self.assertLess(fp.index("MUSIC_PIC_FLOOR"), fp.index("heap_caps_malloc(bytes"))
        jk = body(m, "static void jpg_keep(")
        self.assertIn(">= JPG_KEEP + MUSIC_PIC_FLOOR", jk)

    def test_rescue_does_not_loop(self):
        r = rd("mem_rescue.c")
        t = body(r, "static void rescue_task(void *arg)")
        self.assertIn("if (pooled) bigbuf_trim_all();", t)
        self.assertIn("mem_retake_due(&calm, t, atomic_load(&s_res) != NULL, failed ||", t)   # 30 s calm first (test_mem_giveback.py)
        self.assertIn("#define MEM_RESCUE_HOLD_MS   30000", rd("mem_rescue.h"))


if __name__ == "__main__":
    unittest.main()
