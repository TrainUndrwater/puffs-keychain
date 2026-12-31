"""Messages always shows one of its two talk controls: the microphone, or the talking bar in its place.

29 Dec 2026, 7:20 AM: the microphone was gone in Messages after an animated drawing. The bar was hidden once as
Messages started down and never shown again, and the microphone waited for the call to end: a pull that sprang back
mid-call left neither. The real rule (vc_bar_away) is compiled and run over each case, tick by tick."""
import ctypes
import pathlib
import re
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
IDLE, REC, LEAVE = range(3)
PULL_BACK = [1.0, 0.9, 0.7, 0.7, 0.8, 0.95, 1.0, 1.0]      # held still at 0.7, then let go: springs back
PULL_SHUT = [1.0, 0.8, 0.5, 0.2, 0.0, 0.0]


class MicOrBar(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "vc.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "voicechat_logic.c"), "-lm"], check=True)
        cls.away = ctypes.CDLL(str(so)).vc_bar_away
        cls.away.argtypes = [ctypes.c_bool] * 5
        cls.away.restype = ctypes.c_bool

    def run_ticks(self, heights, phases):
        """[(bar, mic)] a tick, as voicechat.c's tick: the bar's flag, then the phase's end, then the mic."""
        hidden, last, out = False, 1.0, []
        for v, ph in zip(heights, phases):
            leaving = v < last and 0 < v < 1          # nav.c: s_chat_falling and still up
            last = v
            if ph == IDLE:
                hidden = True                         # overlay_off
            else:
                hidden = self.away(hidden, True, leaving, v >= 1, ph == LEAVE)
            out.append((not hidden, hidden))
        return out

    def test_springs_back_in_a_call_or_a_recording(self):
        seen = self.run_ticks(PULL_BACK, [REC] * len(PULL_BACK))
        self.assertEqual([b for b, _ in seen], [True, False, False, False, False, False, True, True])
        self.assertTrue(all(b != m for b, m in seen))

    def test_the_call_ends_halfway_down(self):
        seen = self.run_ticks(PULL_BACK, [REC, REC, REC, LEAVE, LEAVE, LEAVE, LEAVE, IDLE])
        self.assertEqual([b for b, _ in seen], [True] + [False] * 7)   # never flashes back while it goes
        self.assertTrue(all(b != m for b, m in seen))

    def test_put_away_the_bar_never_shows_on_home(self):
        seen = self.run_ticks(PULL_SHUT, [REC] * len(PULL_SHUT))
        self.assertEqual([b for b, _ in seen], [True] + [False] * 5)

    def test_a_call_waiting_on_home_keeps_its_bar(self):
        self.assertFalse(self.away(False, False, False, False, False))

    def test_the_screen_follows_the_rule(self):
        vc = (FW / "voicechat.c").read_text()
        self.assertIn("hide(s_mic, !on || bar_shown());", vc)          # the mic goes by the bar itself, not by the phase
        self.assertIn("return s_ov && !lv_obj_has_flag(s_ov, LV_OBJ_FLAG_HIDDEN);", vc)
        tick = vc[vc.index("static void tick(lv_timer_t *tm)"):]
        self.assertLess(tick.index("hide(s_ov, away);"), tick.index("chat_tick(now, chat);"))
        self.assertEqual(len(re.findall(r"vc_bar_away\(", vc)), 1)


if __name__ == "__main__":
    unittest.main()
