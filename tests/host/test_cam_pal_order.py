"""Camera alert and the pal's frames, in order: on close the pal was called back while
the clip's 464 px frame still slid away (8x "no room for its read stage, largest 240 KB"); on open the clip's room was
judged while the pal was still letting go ("no room, the still stays", free 421 KB, largest 240 KB)."""
import ctypes, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
SRC = r'''
#include "cam_alert_logic.h"
bool ready(bool m, bool a, bool r, long long t) { return camplay_pal_ready(m, a, r, t); }
'''


class Ready(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = Path(tempfile.mkdtemp())
        (d / "t.c").write_text(SRC)
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-I", str(FW), "-o", str(d / "t.so"), str(d / "t.c")], check=True)
        cls.L = ctypes.CDLL(str(d / "t.so"))
        cls.L.ready.argtypes = [ctypes.c_bool, ctypes.c_bool, ctypes.c_bool, ctypes.c_longlong]
        cls.L.ready.restype = ctypes.c_bool

    def test_waits_for_the_pal(self):
        self.assertFalse(self.L.ready(True, True, False, 50))    # still letting go: not judged yet
        self.assertTrue(self.L.ready(True, True, True, 50))      # let go: judged now

    def test_timeout_still_falls_back(self):
        self.assertTrue(self.L.ready(True, True, False, 1000))   # a stuck pal: judged anyway (the still if no room)

    def test_no_wait_without_a_pal_or_player(self):
        self.assertTrue(self.L.ready(True, False, False, 0))     # no pal running (its flag never turns)
        self.assertTrue(self.L.ready(False, True, False, 0))     # not in player mode


class Wired(unittest.TestCase):
    C = (FW / "cam_alert.c").read_text()

    def test_open_waits(self):
        self.assertIn("&& camplay_pal_ready(s_player_mode, sprites_active(), sprites_frames_released(), (long long)(now_ms() - s_pm.on_at))) {", self.C)
        self.assertIn("#define CAMPLAY_PAL_WAIT_MS 1000", (FW / "cam_alert_logic.h").read_text())

    def test_close_pal_after_the_slide_frame(self):
        lb = self.C[self.C.index("static void leave_begin(void)"):]
        lb = lb[:lb.index("\n}\n")]
        self.assertIn("if (!s_slide_own) player_mode(false);", lb)
        fa = self.C[self.C.index("static void free_all(void)"):]
        fa = fa[:fa.index("\n}\n")]
        self.assertLess(fa.index("slide_pic_drop();"), fa.index("if (!s_room_held) player_mode(false);"))   # its 420 KB first

    def test_second_alert_during_close(self):
        # player mode stays on while the frame slides: a second alert's player_mode(true) is a no-op, and the pal is
        # called back once, by free_all, when the last picture has gone
        pm = self.C[self.C.index("static void player_mode(bool on)"):]
        self.assertIn("if (on == s_player_mode) return;", pm[:400])


if __name__ == "__main__":
    unittest.main()


class ReplaceKeepsPlayerMode(unittest.TestCase):
    """Measured: a player opened over an open one called the pal back ("coming back") and freed it
    again in the same second; the pal tried its 283 KB read stage 11 times while the new player took the room."""
    C = (FW / "cam_alert.c").read_text()

    def test_close_then_reopen_keeps_the_pal_away(self):
        sh = self.C[self.C.index("static void show(const char *id"):]
        keep = sh.index("if (s_root && s_player_mode) s_room_held = true;")
        self.assertLess(keep, sh.index("free_all();"))                       # held before the old player goes...
        fa = self.C[self.C.index("static void free_all(void)"):]
        self.assertIn("if (!s_room_held) player_mode(false);", fa[:fa.index("\n}\n")])   # ...so free_all skips the call-back
        self.assertLess(sh.index("free_all();"), sh.index("s_room_held = false;"))       # and the new player owns it after

    def test_a_first_open_is_unchanged(self):
        # no player open: nothing held, player mode turns on as before (a no-op only when it's already on)
        self.assertIn("if (on == s_player_mode) return;", self.C)


class PairWaitNotForNothing(unittest.TestCase):
    """"one buffer, no room for its pair in 1014 ms" on both clips: the pal had already let
    go, so the wait couldn't bring a second 420 KB block, only a second's delay."""

    @classmethod
    def setUpClass(cls):
        d = Path(tempfile.mkdtemp())
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-I", str(FW), "-o", str(d / "l.so"), str(FW / "camplay_logic.c")], check=True)
        cls.L = ctypes.CDLL(str(d / "l.so"))
        cls.L.camplay_pair_futile.argtypes = [ctypes.c_bool, ctypes.c_bool]
        cls.L.camplay_pair_futile.restype = ctypes.c_bool

    def test_rule(self):
        self.assertFalse(self.L.camplay_pair_futile(True, False))   # the pal still letting go: worth the wait
        self.assertTrue(self.L.camplay_pair_futile(True, True))     # let go already: play from one buffer now
        self.assertTrue(self.L.camplay_pair_futile(False, False))   # no pal: nothing is coming

    def test_wired(self):
        play = (FW / "camplay.c").read_text()
        self.assertIn("if (!camplay_pair_gives_up(waited) && !camplay_pair_futile(sprites_active(), sprites_frames_released())) {", play)
        self.assertIn('#include "sprites.h"', play)
