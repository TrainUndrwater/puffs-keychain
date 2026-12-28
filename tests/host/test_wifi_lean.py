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
        self.assertIn("#define CAM_WINDOW_MS 20000", m)
        self.assertNotIn("cam_window_until = now_ms() + 25000;", m)
        i = m.index("if (base && (rw == CAM_WIFI_CHECK || night)) {")
        blk = m[i:i + 2900]
        self.assertIn("watch_camera_checks_done() != cam_done_at", blk)
        self.assertLess(blk.index("cam_done_at = watch_camera_checks_done();"), blk.index("watch_camera_check();"))
        self.assertIn('"camera check done in %d ms"', blk)
        w = rd("watch.c")
        j = w.index("static void pending_job(char *buf, int cap)")
        self.assertLess(w.index("pending_ask(buf, cap);", j), w.index("s_cam_checks++;", j))   # counted after, alert up or not


class NightCheck(unittest.TestCase):
    """Owner, 20 Dec 10:59 PM: resting on battery from 9:30 PM to 7 AM, one short check-in an hour to send battery.log
    and fetch a waiting build. No camera alert, no screen, no sound."""
    def setUp(self):
        self.m = rd("main.c")
        i = self.m.index("bool night = base && rw == CAM_WIFI_NIGHT;")
        self.blk = self.m[i:self.m.index("sync_enable(want);", i)]

    def test_hourly_and_short(self):
        self.assertIn("#define NIGHT_CHECK_MS (60 * 60 * 1000)", self.m)
        self.assertIn("int64_t every = night ? NIGHT_CHECK_MS : ble_check_every_ms(linked, CAM_CHECK_MS);", self.blk)
        self.assertIn("if (night != night_was) { night_was = night; cam_check_at = cam_window_until = 0; }", self.blk)
        self.assertIn("cam_window_until = now_ms() + CAM_WINDOW_MS;", self.blk)   # the dot's own 15 s at most
        self.assertIn("if (night && mac_status_checks() != night_checks && s_push_oks != night_oks) cam_window_until = 0;", self.blk)
        self.assertIn("s_checks++;", rd("mac_status.c"))

    def test_no_alert_no_screen_no_sound(self):
        self.assertIn("cam_asked = night;", self.blk)            # the cameras aren't asked
        self.assertIn("if (nudge && !night) {", self.blk)
        w = rd("watch.c")
        self.assertIn("if (id && !s_night && cam_alert_id_ok(id)) post_job(J_CAMNEW", w)   # nor taken from the check-in
        self.assertIn("if (!s_night && (s_poll_now || now_ms() > next_poll)", w)
        self.assertLess(self.blk.index("watch_night(night);"), self.blk.index("want = true;"))
        for loud in ("screen_wake", "haptic_", "audio_chime", "ui_micro", "app_post"):
            self.assertNotIn(loud, self.blk)
        self.assertIn("cam_pending_t what = quiet ? CAM_DROP", rd("cam_alert.c"))

    def test_its_cost_is_logged(self):
        self.assertIn('"night check: Wi-Fi on %d.%d s, %d mV before, %d on, %d a minute later, Mac %s, log %s"', self.blk)
        cap = int(rd("batlog_push_logic.h").split("BATLOG_PUSH_CAP ")[1].split()[0])
        self.assertGreater(cap, 65 * 220)      # an hour of ticks, none dropped
        self.assertLess(cap, 16384)            # the bridge's most (puffs_bridge.py, /batlog)

    def test_an_update_at_night_is_kept(self):
        # 26 Dec: held on for the whole 10 minutes an unmarked build gets to join (ota_guard_logic.h)
        self.assertIn("if (base && ota_settling() && now_ms() < OTA_NO_WIFI_MS + 60000) want = true;", self.blk)


class VersionIsTheCommit(unittest.TestCase):
    def test_no_tag_names(self):
        c = (Path(__file__).resolve().parents[2] / "firmware" / "CMakeLists.txt").read_text()
        self.assertLess(c.index("git describe --always --dirty --abbrev=7 --match no-tag-like-this"), c.index("project(puffs)"))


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
