"""Calm under a call (28 Dec 19:06: the face came back mid-call behind Messages; internal RAM fell to 11 KB, block 3).
The face's return waits only while a call is live AND Messages or the drawer covers home whole; a call from home keeps
the face moving, and home never sits without a face: home in sight or the call over, and the return goes on at once.
The 8 KB card-read buffer and the JPEG tables are not taken from internal RAM during a call; the decoder goes when the
camera closes."""
import ctypes, pathlib, re, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
rd = lambda n: (FW / n).read_text()
OFF, CONNECTING, LISTENING, LOOKING, ENDED = range(5)


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "cc.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-I", str(FW), "-o", str(so), str(FW / "calm_call_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        for f in ("calm_call_live", "calm_face_back_held", "calm_iram_take_ok"):
            getattr(cls.lib, f).restype = ctypes.c_bool
        cls.lib.calm_face_back_held.argtypes = [ctypes.c_bool] * 4
        cls.lib.calm_iram_take_ok.argtypes = [ctypes.c_bool]

    def test_live_states(self):
        self.assertEqual([self.lib.calm_call_live(s) for s in range(5)], [False, True, True, True, False])

    def test_call_from_home_keeps_the_face(self):
        # home in sight (no sheet over it): never held, whether or not the face is out
        for out in (False, True):
            self.assertFalse(self.lib.calm_face_back_held(True, out, False, False))

    def test_held_only_under_a_sheet_in_a_call_after_camera(self):
        self.assertTrue(self.lib.calm_face_back_held(True, True, True, False))
        self.assertFalse(self.lib.calm_face_back_held(True, False, True, False))   # nothing out: nothing to hold

    def test_call_over_or_home_shown_lets_it_back(self):
        self.assertFalse(self.lib.calm_face_back_held(False, True, True, False))   # call ended
        self.assertFalse(self.lib.calm_face_back_held(True, True, False, False))   # the user went home

    def test_back_once_nothing_moves(self):   # 29 Dec: stops of 120 ms and more as the face came back mid-movement
        w = self.lib.calm_back_waits
        w.restype, w.argtypes = ctypes.c_bool, [ctypes.c_int64] * 3
        self.assertTrue(w(1000, 0, 1299))             # given back: still for 300 ms first
        self.assertFalse(w(1000, 0, 1300))
        self.assertTrue(w(1000, 1500, 1799))          # moved since: from its end
        self.assertFalse(w(1000, 1500, 1800))
        self.assertFalse(w(1000, 4000, 4000))         # never kept still for good
        s, nav = rd("sprites.c"), rd("nav.c")
        self.assertIn("HOLD_SHEET = 1, HOLD_DRAG = 2, HOLD_PANEL = 4", " ".join(nav.split()))
        self.assertIn("HOLD_COVER = 8 }", nav)
        back = s[s.index("if (s_rel_gone) {"):]
        self.assertLess(back.index("face_back_waits()"), back.index("frames_rebuild()"))
        self.assertIn("if (s_back_still && !s_paused && !held()) {", s)
        self.assertIn("pal: handover: back, waited %d ms", s)

    def test_iram(self):
        self.assertFalse(self.lib.calm_iram_take_ok(True))
        self.assertTrue(self.lib.calm_iram_take_ok(False))


class Wired(unittest.TestCase):
    def test_return_paths_only(self):
        s = rd("sprites.c")
        # only the two return paths (frames back after the camera/an app; the lent block after a still) consult it:
        # the playing loop never does, so a call from home keeps the face moving
        self.assertEqual(s.count("face_back_held()"), 2)   # the two return paths, nowhere else
        self.assertIn("            if (face_back_held()) { vTaskDelay(pdMS_TO_TICKS(30)); continue; }", s)
        self.assertIn("if (s_one_req || s_rel_req || face_back_held() || face_back_waits()) { ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(30)); continue; }", s)
        self.assertIn("calm_face_back_held(calm_call_live(live_state()), true, nav_sheet_covers_home(), nav_fold_settling())", s)
        # back within ~300 ms of home in sight: rechecked every 30 ms, then the rebuild's first frame at once
        self.assertIn("s_rebuilt_show = true;", s)

    def test_sheet_whole_only(self):
        # sliding down (v < 1) already counts as home in sight: the face is rebuilt during the slide
        self.assertIn("bool nav_sheet_covers_home(void) { return s_v[SHEET_CHAT] >= 1.0f || s_v[SHEET_TRAY] >= 1.0f; }", rd("nav.c"))

    def test_internal_ram_waits_in_a_call(self):
        s = rd("sprites.c")
        self.assertEqual(s.count("if (!bounce && calm_iram_take_ok(calm_call_live(live_mem_state())) && iram_room("), 2)
        self.assertEqual(len(re.findall(r"if \(!bounce && iram_room\(", s)), 0)
        self.assertIn("if (!calm_iram_take_ok(calm_call_live(live_mem_state()))) return false;", rd("jpeg_mem.c"))
        lv = rd("live.c")   # a practice call: the same rule, from its first piece to its last
        sim = lv[lv.index("static void sim_task("):lv.index("bool live_sim_start(void)")]
        self.assertLess(sim.index("atomic_store(&s_sim_live, true);"), sim.index("call_room("))
        self.assertGreater(sim.index("atomic_store(&s_sim_live, false);"), sim.index("callsim %u internal KB"))

    def test_decoder_goes_with_the_camera(self):
        self.assertIn("camplay_cam_closed();", rd("cam_alert.c"))
        c = rd("camplay.c")
        self.assertIn("void camplay_cam_closed(void) { s_dec_drop = true; }", c)
        self.assertIn("if (s_dec) { jpeg_dec_close(s_dec); s_dec = NULL; ESP_LOGI(TAG, \"camera closed: JPEG decoder released\"); }", c)
        self.assertIn("    idle_release();\n    cam_closed_release();", c)   # the worker's pass


class CrashRecord(unittest.TestCase):
    def test_it_fits(self):   # 29 Dec 3:57 PM: a panic with no record (64 KB kept for it)
        d = (FW.parent / "sdkconfig.defaults").read_text()
        self.assertIn("\nCONFIG_ESP_COREDUMP_MAX_TASKS_NUM=10\n", d)
        self.assertIn("\nCONFIG_ESP_COREDUMP_LOGS=n\n", d)


if __name__ == "__main__":
    unittest.main()
