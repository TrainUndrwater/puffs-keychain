"""A live camera alert closed itself at 30 s from opening while its clip still
downloaded on weak Wi-Fi (19 and 16 of 25 frames). It now waits for the clip to play through once,
never past 60 s; a download that stopped still goes at 30 s; one you opened, or a swipe or tap, as before."""
import ctypes, pathlib, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


class Rule(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "t.c").write_text('#include "cam_alert_logic.h"\n'
                               'bool due(long long a, bool p, long long s) { return cam_alert_close_due(a, p, s); }\n')
        subprocess.run(["cc", "-shared", "-fPIC", "-I", str(FW), "-o", str(d / "t.so"), str(d / "t.c")], check=True)
        cls.f = ctypes.CDLL(str(d / "t.so")).due
        cls.f.argtypes = [ctypes.c_longlong, ctypes.c_bool, ctypes.c_longlong]
        cls.f.restype = ctypes.c_bool

    def test_rules(self):
        f = self.f
        self.assertFalse(f(29999, True, 0))         # never before 30 s
        self.assertTrue(f(30000, True, 0))          # played through once: 30 s as before
        self.assertFalse(f(30000, False, 1500))     # still coming in (a frame 1.5 s ago): it waits
        self.assertFalse(f(59999, False, 1500))
        self.assertTrue(f(60000, False, 1500))      # the hard limit
        self.assertTrue(f(30000, False, 5000))      # its frames stopped coming: 30 s
        self.assertFalse(f(31000, False, 4999))


class Wired(unittest.TestCase):
    def test_cam_alert(self):
        c = (FW / "cam_alert.c").read_text()
        self.assertIn("if (!s_opened && cam_alert_close_due(on, passed, since)) {", c)
        self.assertNotIn("if (!s_opened && on >= CAM_ALERT_MS) leave(true);", c)
        self.assertIn("else if (!app_screen_awake() || (talking && !s_still_only)) leave(false);", c)   # sleep or an ask: at once
        p = (FW / "camplay.c").read_text()
        i = p.index("void camplay_progress(")
        b = p[i:p.index("\n}\n", i)]
        self.assertIn("*passed_once = !s.on || s.still || s.passes >= 1;", b)
        self.assertIn("lock();", b)
