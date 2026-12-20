"""Less Wi-Fi on battery (owner, 19 Dec 11:30 AM, options 2 and 4):
- the green dot's camera check turns Wi-Fi off as soon as the check is over (15 s at most, was 25 s
  every time);
- at home the keychain's check-in is held by the bridge until something changes (up to 50 s),
  falling back to the 5 s / 20 s cadence with an older bridge, away, or after a failure."""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
M = ROOT / "firmware" / "main"
rd = lambda f: (M / f).read_text()


class DotWindow(unittest.TestCase):
    def test_ends_when_check_done(self):
        m = rd("main.c")
        self.assertIn("#define CAM_WINDOW_MS 15000", m)
        self.assertNotIn("cam_window_until = now_ms() + 25000;", m)
        i = m.index("if (base && rw == CAM_WIFI_CHECK) {")
        blk = m[i:i + 2000]
        self.assertIn("watch_camera_checks_done() != cam_done_at", blk)
        self.assertLess(blk.index("cam_done_at = watch_camera_checks_done();"), blk.index("watch_camera_check();"))
        self.assertIn('"camera check done in %d ms"', blk)
        w = rd("watch.c")
        j = w.index("static void pending_job(char *buf, int cap)")
        self.assertLess(w.index("pending_ask(buf, cap);", j), w.index("s_cam_checks++;", j))   # counted after, alert up or not


class HeldCheckIn(unittest.TestCase):
    def test_keychain_asks_to_hold(self):
        s = rd("mac_status.c")
        self.assertIn("#define HOLD_S      50", s)
        self.assertIn('bool hold = last_ok && s_v[0] && !sync_away() && !ota_settling();', s)
        # a new build's "good" isn't stuck behind a 50 s hold (19 Dec: 147 s to good)
        o = rd("ota.c")
        self.assertIn("bool ota_settling(void) { return s_settling || s_report_due; }", o)
        self.assertLess(o.index('report("good", "", 0);'), o.index("s_settling = false;"))
        self.assertIn('"%s/status?wait=%d&v=%s", sync_bridge_url(), HOLD_S, s_v', s)
        self.assertIn(".timeout_ms = hold ? (HOLD_S + 8) * 1000 : 3000", s)
        self.assertIn("vTaskDelay(pdMS_TO_TICKS(HOLD_GAP_MS));", s)   # never a tight loop
        self.assertIn("if (!ok) s_v[0] = 0;", s)                     # a failure: back to the plain cadence
        self.assertIn('strspn(v->valuestring, "0123456789abcdef")', s)  # the key goes in a signed URL: hex only

    def test_bridge_holds(self):
        b = (ROOT / "companion" / "puffs_bridge.py").read_text()
        self.assertIn("while status_key(body) == seen and time.time() < until:", b)
        self.assertIn('body["v"] = status_key(body)', b)


if __name__ == "__main__":
    unittest.main()
