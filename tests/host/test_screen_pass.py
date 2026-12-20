"""19 Dec 4:00 PM: one light screen pass on the keychain, armed from the Mac with no cable (the bridge's answer
to the battery.log push). It never taps, never drags across a control, plays nothing, changes nothing."""
import ctypes, pathlib, re, subprocess, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
SP = (FW / "screen_pass.c").read_text()


def steps():
    return re.findall(r'\{ "([^"]+)", (\d+) \}', SP[SP.index("STEPS[] = {"):SP.index("};", SP.index("STEPS[] = {"))])


class PassIsSafe(unittest.TestCase):
    def test_only_screens_and_drags(self):
        allowed = ("awake", "home", "wait", "apps", "settings", "haptics", "chat", "stroke ")
        for cmd, _ in steps():
            c = cmd.split(":", 1)[1] if re.match(r"m\d+:", cmd) else cmd
            self.assertTrue(c in allowed[:-1] or c.startswith("stroke "), c)
            self.assertNotIn("haptics:", cmd)   # a Haptics row plays its pattern
            if c.startswith("stroke "):
                x0, y0, x1, y1, ms = map(int, c.split()[1:])
                self.assertGreaterEqual(abs(y1 - y0) + abs(x1 - x0), 150, c)   # a drag, never a tap
                self.assertIn(x0, (110, 233))                                 # labels side, or the middle edge swipes
                if x0 == 233:
                    self.assertTrue(y0 <= 10 or y0 >= 450, c)                 # only the edge pulls go down the middle

    def test_waits_for_idle_and_day(self):
        poll = SP[SP.index("void screen_pass_poll(void)"):]
        self.assertIn("if (idle < 120000) return;", poll)
        self.assertIn("cam_quiet_now()", poll)

    def test_armed_by_the_bridge(self):
        m = (FW / "main.c").read_text()
        self.assertIn('if (!strncmp(out, "ok selftest", 11)) screen_pass_arm();', m)
        self.assertIn("screen_pass_poll();", m)
        self.assertIn('#include "selftest.h"', m)   # the day-one hardware check is still there
        b = (ROOT / "companion" / "puffs_bridge.py").read_text()
        self.assertIn('if self.path == "/api/screen-pass" and self.client_address[0] in ("127.0.0.1", "::1"):', b)
        self.assertIn('go = SCREEN_PASS.pop("armed", False)', b)
        self.assertIn('"screen_pass.c"', (FW / "CMakeLists.txt").read_text())


class MeterCompact(unittest.TestCase):
    def test_short_line(self):
        so = pathlib.Path(tempfile.mkdtemp()) / "p.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(FW / "perf_logic.c")], check=True)
        f = ctypes.CDLL(str(so)).perf_meter_compact
        out = ctypes.create_string_buffer(112)
        j = (b'{"k":"meter","name":"stroke 110 380 110 120 300","span_ms":1500,"cmd_ms":2,"frames":40,"fps":41.5,'
             b'"active_ms":940,"first_ms":12,"ravg":9.1,"rmax":31.2,"r33":0,"r50":0,"g33":2,"g50":0,"gmax":44.0,'
             b'"flush":3.1,"int_min":40960}')
        self.assertTrue(f(j, out, 112))
        self.assertEqual(out.value, b"st stroke 110 380 110 120 300 fps 41.5 fr 40 rmax 31 gmax 44 g33 2 imin 40")
        self.assertFalse(f(b'{"k":"shot"}', out, 112))


if __name__ == "__main__":
    unittest.main()


class TouchStopsIt(unittest.TestCase):
    """Coordinator, 19 Dec 4:18 PM: a real finger aborts the pass at once, back to home, armed again for later."""
    def test_abort(self):
        t = SP[SP.index("static void st_task(void *arg)"):]
        self.assertIn("ui_fps_watch_real();", t)
        self.assertIn("aborted = touched_since(t0);", t)
        self.assertIn('use_log("st aborted by touch");', t)
        self.assertIn("s_armed = true;", t)
        fps = (FW / "ui_fps.c").read_text()
        rd = fps[fps.index("static void read_cb("):fps.index("\n}\n", fps.index("static void read_cb("))]
        self.assertIn("if (d->state == LV_INDEV_STATE_PRESSED) s_real_press = esp_timer_get_time();", rd)
