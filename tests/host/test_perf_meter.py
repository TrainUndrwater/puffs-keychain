"""Perf work, 13 Dec (owner: "free RAM and get close to 30 fps, all tests automated"): the frame
meter's arithmetic, and that the measuring hooks cannot touch anything real: made-up alerts are
never sent to the bridge or spoken, Music pages change by command (no tap), the USB command
channel is only in measurement builds."""
import ctypes, json, subprocess, tempfile, unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"


class Stats(ctypes.Structure):
    _fields_ = [("t0", ctypes.c_int64), ("first", ctypes.c_int64), ("last", ctypes.c_int64), ("r0", ctypes.c_int64),
                ("rsum", ctypes.c_int64), ("flush_sum", ctypes.c_int64),
                ("frames", ctypes.c_int32), ("rmax", ctypes.c_int32), ("r33", ctypes.c_int32), ("r50", ctypes.c_int32),
                ("g33", ctypes.c_int32), ("g50", ctypes.c_int32), ("gmax", ctypes.c_int32), ("int_min", ctypes.c_uint32)]


class PerfMeter(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "p.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "perf_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.perf_stats_reset.argtypes = [ctypes.POINTER(Stats), ctypes.c_int64]
        cls.lib.perf_stats_render_start.argtypes = [ctypes.POINTER(Stats), ctypes.c_int64]
        cls.lib.perf_stats_render_ready.argtypes = [ctypes.POINTER(Stats), ctypes.c_int64, ctypes.c_uint32]
        cls.lib.perf_stats_flush.argtypes = [ctypes.POINTER(Stats), ctypes.c_int64]
        cls.lib.perf_stats_json.argtypes = [ctypes.POINTER(Stats), ctypes.c_char_p, ctypes.c_int, ctypes.c_int, ctypes.c_char_p, ctypes.c_int]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_frames(self, frames, t0=1_000_000):
        """frames: (start_us, end_us, internal_free) after t0"""
        s = Stats()
        self.lib.perf_stats_reset(ctypes.byref(s), t0)
        for a, b, free in frames:
            self.lib.perf_stats_render_start(ctypes.byref(s), t0 + a)
            self.lib.perf_stats_flush(ctypes.byref(s), 2000)
            self.lib.perf_stats_render_ready(ctypes.byref(s), t0 + b, free)
        out = ctypes.create_string_buffer(600)
        self.lib.perf_stats_json(ctypes.byref(s), b"swipe", 1500, 7, out, 600)
        return json.loads(out.value)

    def test_steady_30_fps(self):
        # 31 frames, one every 33.3 ms, each drawn in 20 ms, the first 100 ms after the command
        j = self.run_frames([(100_000 + i * 33_333 - 20_000, 100_000 + i * 33_333, 50_000 - i) for i in range(31)])
        self.assertEqual(j["frames"], 31)
        self.assertAlmostEqual(j["fps"], 30.0, delta=0.1)
        self.assertEqual(j["first_ms"], 100)
        self.assertAlmostEqual(j["ravg"], 20.0, delta=0.1)
        self.assertEqual((j["r33"], j["r50"], j["g50"]), (0, 0, 0))
        self.assertEqual(j["int_min"], 50_000 - 30)
        self.assertEqual(j["cmd_ms"], 7)
        self.assertAlmostEqual(j["flush"], 2.0, delta=0.01)

    def test_slow_frames_and_the_longest_gap(self):
        j = self.run_frames([(0, 10_000, 9), (10_000, 50_000, 9), (50_000, 110_000, 9), (300_000, 310_000, 9)])
        self.assertEqual(j["r33"], 2)      # 40 and 60 ms renders
        self.assertEqual(j["r50"], 1)      # 60 ms
        self.assertEqual(j["g33"], 3)      # gaps 40, 60, 200 ms
        self.assertEqual(j["g50"], 2)
        self.assertAlmostEqual(j["gmax"], 200.0, delta=0.1)
        self.assertAlmostEqual(j["rmax"], 60.0, delta=0.1)

    def test_fps_is_over_the_moving_stretch_not_the_window(self):
        # a swipe that settles after 0.2 s inside a 1.5 s window is not a 4 fps swipe
        j = self.run_frames([(i * 20_000, i * 20_000 + 15_000, 9) for i in range(11)])
        self.assertAlmostEqual(j["fps"], 50.0, delta=0.1)
        self.assertEqual(j["active_ms"], 200)

    def test_nothing_drawn(self):
        j = self.run_frames([])
        self.assertEqual((j["frames"], j["fps"], j["first_ms"], j["int_min"]), (0, 0.0, -1, 0))

    def test_a_frame_begun_before_the_meter_is_not_counted(self):
        s = Stats()
        self.lib.perf_stats_reset(ctypes.byref(s), 0)
        self.lib.perf_stats_render_ready(ctypes.byref(s), 5000, 1)
        self.assertEqual(s.frames, 0)


class HooksAreSafe(unittest.TestCase):
    def test_made_up_alerts_never_reach_the_bridge_or_the_speaker(self):
        w = (FW / "watch.c").read_text()
        self.assertIn('if (!perf_alert(id) && !screen_pass_running()) post_job(J_SAY, id, "q&chat=1");', w)
        self.assertIn('if (may_mark(s_clear_id, "swiped away")) post_job(J_ACT, s_clear_id, "no");', w)
        mm = w[w.index("static bool may_mark("):]
        self.assertIn("if (perf_alert(id)) return false;", mm[:mm.index("\n}\n")])
        # every other bridge call about an alert takes an id a made-up one can't have reached
        self.assertEqual(w.count('post_job(J_SAY, id, "q&chat=1")'), 1)
        self.assertEqual(w.count('post_job(J_ACT, s_clear_id, "no")'), 1)

    def test_real_alerts_cannot_arrive_under_the_test_finger(self):
        w = (FW / "watch.c").read_text()
        ps = w[w.index("static void parse_summary(const char *buf)"):]
        self.assertTrue(ps.split("{", 1)[1].lstrip().startswith("if (now_ms() < s_perf_until) return;"))
        run = (ROOT / "tools" / "perf_run.py").read_text()
        self.assertIn('p.get("card") and p.get("perf")', run)   # no stroke on a card unless it is a made-up one

    def test_music_is_never_tapped(self):
        run = (ROOT / "tools" / "perf_run.py").read_text()
        music = run[run.index("# ---- Music"):run.index("# ---- Alerts")]
        for line in music.splitlines():
            if "stroke" in line:
                x0, y0, x1, y1 = [int(v) for v in line.split('"stroke ')[1].split('"')[0].split()[:4]]
                self.assertEqual(x0, x1)                 # straight up or down: music_vol_gesture -> never a volume
                self.assertGreater(abs(y1 - y0), 100)    # and never a tap
        m = (FW / "music.c").read_text()
        hook = m[m.index("bool music_perf_show(const char *what)"):]
        hook = hook[:hook.index("\n}\n")]
        self.assertNotIn("post_job(J_ACT", hook)
        self.assertNotIn("send_volume", hook)

    def test_watching_and_settings_are_only_scrolled(self):
        run = (ROOT / "tools" / "perf_run.py").read_text()
        part = run[run.index("# ---- Settings and Watching"):run.index("# ---- Pals")]
        self.assertNotIn('"left"', part)
        self.assertNotIn('"right"', part)

    def test_usb_channel_only_in_measurement_builds(self):
        p = (FW / "perf.c").read_text()
        self.assertIn("#if CONFIG_PUFFS_PERF_SERIAL\n#include \"hal/usb_serial_jtag_ll.h\"", p)
        self.assertIn("#else\nvoid perf_serial_start(void) {}", p)
        k = (FW / "Kconfig.projbuild").read_text()
        entry = k[k.index("config PUFFS_PERF_SERIAL"):]
        self.assertIn("default n", entry[:200])
        self.assertNotIn("PERF_SERIAL", (ROOT / "firmware" / "sdkconfig.defaults").read_text())

    def test_chatscroll_variants_put_everything_back(self):
        n = (FW / "nav.c").read_text()
        self.assertIn("for (int i = 0; i < s_st_nhidden; i++) lv_obj_remove_flag(s_st_hidden[i], LV_OBJ_FLAG_HIDDEN);", n)
        self.assertIn("if (s_st_opaque && !lv_obj_has_flag(s_chat_bg, LV_OBJ_FLAG_HIDDEN)) lv_obj_set_style_bg_opa(s_chat_sheet, LV_OPA_TRANSP, 0);", n)

    def test_seeded_chat_rows_are_never_saved(self):
        n = (FW / "nav.c").read_text()
        seed = n[n.index("static void chat_seed(int pairs)"):]
        seed = seed[:seed.index("\n}\n")]
        self.assertNotIn("chat_save", seed)


if __name__ == "__main__":
    unittest.main()
