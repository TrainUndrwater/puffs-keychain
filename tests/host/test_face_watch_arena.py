"""28 Dec: the missing-face watchdog rewritten for the arena. The pre-arena one (5ae9e621 on buzz-ladder) gave every
lend back itself; with the arena an app's lend is its own business (arena_lend / arena_lend_one), so the face watch
fires only when NOTHING lends the face: home settled (no panel, app or sheet, nothing moving, no hold), no arena
holder, no one-block lend, not the Pals picker, no install, call, recording, quick ask, clip/camera or Music, and no
face frame for 3 s. Then the face's own frame pair is taken back (stale lend state ended, on the player task) and
the face reloaded, logged "face watch: <reason> — reloaded". At most once per 30 s; three in 5 min: logged, and no
more tries till an app closes. Logic in face_watch_logic.c (run here); what sprites.c must hold is read from it."""
import ctypes, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
SP = (FW / "sprites.c").read_text()
WAIT, FIRE, LAST = 0, 1, 2


class FaceWd(ctypes.Structure):   # face_watch_logic.h face_wd_t
    _fields_ = [("watching", ctypes.c_bool), ("stopped", ctypes.c_bool), ("since_ms", ctypes.c_int64), ("n", ctypes.c_int),
                ("fired_ms", ctypes.c_int64 * 3)]


def body(src, head):
    s = src[src.index(head):]
    return s[:s.index("\n}\n")]


class Rules(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "fw.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "face_watch_logic.c")], check=True)
        L = cls.L = ctypes.CDLL(str(so))
        L.face_wd_step.argtypes = [ctypes.POINTER(FaceWd), ctypes.c_bool, ctypes.c_bool, ctypes.c_int64, ctypes.c_int64]
        L.face_wd_step.restype = ctypes.c_int

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_home(self, w, start, end, eligible=lambda t: True, last_frame=lambda t: 0, closed=lambda t: False):
        out = []
        for t in range(start, end, 250):
            r = self.L.face_wd_step(ctypes.byref(w), eligible(t), closed(t), t, last_frame(t))
            if r: out.append((t, r))
        return out

    def test_three_seconds_then_30_s_apart_then_stops(self):
        w = FaceWd()
        got = self.run_home(w, 1000, 400000)   # the face never comes back
        self.assertEqual(got, [(4000, FIRE), (34000, FIRE), (64000, LAST)])   # three in 5 min: stopped
        self.assertTrue(w.stopped)

    def test_an_app_close_brings_three_fresh_tries(self):
        w = FaceWd()
        self.run_home(w, 0, 100000)
        closed_at = 120000
        got = self.run_home(w, 100000, 260000, eligible=lambda t: not (115000 <= t < closed_at),
                            closed=lambda t: t == closed_at)
        self.assertEqual(got, [(123000, FIRE), (153000, FIRE), (183000, LAST)])

    def test_stopped_stays_stopped_without_an_app_close(self):
        w = FaceWd()
        self.run_home(w, 0, 100000)
        got = self.run_home(w, 100000, 900000, eligible=lambda t: not (200000 <= t < 210000))   # a sheet came and went
        self.assertEqual(got, [])

    def test_spread_out_fires_never_stop_it(self):
        # one stall every 4 min: never three inside 5 min
        w = FaceWd()
        stalls = [0, 240000, 480000, 720000]
        last = lambda t: t if not any(s <= t < s + 5000 for s in stalls) else max(s for s in stalls if s <= t)   # noqa: E731
        got = self.run_home(w, 250, 800000, last_frame=last)
        self.assertEqual([r for _, r in got], [FIRE] * 4)
        self.assertFalse(w.stopped)

    def test_a_playing_face_never_fires(self):
        w = FaceWd()
        self.assertEqual(self.run_home(w, 0, 60000, last_frame=lambda t: t - t % 66), [])

    def test_counted_from_eligibility_not_the_old_frame(self):
        # the last frame was before Music opened (a lend: not eligible); home settled again at 20 s
        w = FaceWd()
        got = self.run_home(w, 0, 30000, eligible=lambda t: t >= 20000, last_frame=lambda t: 1000)
        self.assertEqual(got[0], (23000, FIRE))

    def test_not_eligible_never_fires(self):   # a lend, an install, a call, a recording, a clip, Music...
        w = FaceWd()
        self.assertEqual(self.run_home(w, 0, 400000, eligible=lambda t: False), [])


class Wiring(unittest.TestCase):
    T = body(SP, "static void face_wd_tick(lv_timer_t *tm)")

    def test_never_while_anything_lends_the_face(self):
        self.assertIn("bool unlent = !s_rel_who && !s_rel_req && !s_one_req && !s_lend;", self.T)
        e = self.T[self.T.index("bool eligible"):self.T.index(";", self.T.index("bool eligible"))]
        for c in ("unlent", "!busy", "!app", "!s_hold", "!s_paused", "!s_guest_img", "nav_home_settled()",
                  "!pwrsleep_light_on()", "!avatar_rest_stage()", "lv_obj_is_visible(s_img)"):
            self.assertIn(c, e)

    def test_never_in_an_install_call_recording_clip_camera_or_music(self):
        b = self.T[self.T.index("bool busy"):self.T.index(";", self.T.index("bool busy"))]
        for c in ("ota_pulling()", "live_busy()", "calm_call_live(live_state())", "audio_note_active()", "camplay_busy()",
                  "cam_alert_showing()", "talk_busy()"):
            self.assertIn(c, b)
        self.assertIn("const char *app = nav_app_name();", self.T)   # Music (any app) open: never

    def test_never_gives_back_anothers_lend(self):
        for c in ("sprites_release_frames_for(", "arena_lend", "sprites_lend_one(", "s_rel_who =", "s_hold &="):
            self.assertNotIn(c, self.T)

    def test_logs_and_reloads(self):
        self.assertIn('"face watch: %s — reloaded (last frame %d s; PSRAM %u, largest %u KB)"', self.T)
        self.assertIn('"face watch: %d reloads in %d min, no more tries till an app closes"', self.T)
        self.assertLess(len("face watch: no room for frames — reloaded (last frame 999 s; PSRAM 9999, largest 9999 KB)"
                            .encode()), 112)
        for c in ("s_wd_take = true;", "s_reopen = true;", "s_wd_kick = true;", "sprites_poke();"):
            self.assertIn(c, self.T)
        self.assertIn("bool closed = s_wd_app_was && !app;", self.T)

    def test_player_task_takes_the_pair_back_safely(self):
        k = SP[SP.index("if (s_wd_kick) {"):SP.index("// ---- camera player mode")]
        lock, chk = k.index("bsp_display_lock(-1);"), k.index("if (!s_rel_req && !s_one_req) {")
        self.assertLess(lock, chk)                          # the lend state read under its own lock
        self.assertLess(chk, k.index("bigbuf_fixed_lend(false);"))
        self.assertLess(k.index("bigbuf_fixed_lend(false);"), k.index("bsp_display_unlock();"))
        self.assertIn("wd_release = !s_rel_gone && !s_one_gone &&", k)
        # the taking back is the release path's (file closed, frames let go), then the rebuild from its own blocks
        self.assertIn("if ((s_rel_req || wd_release) && !s_rel_gone) {", SP)
        self.assertIn("lv_timer_create(face_wd_tick, FACE_RETRY_MS, NULL);", body(SP, "bool sprites_start(lv_obj_t *img)"))


if __name__ == "__main__":
    unittest.main()
