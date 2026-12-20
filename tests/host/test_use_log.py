"""Real-use numbers go to battery.log (18 Dec, the Watch face): the home sheets' fps tagged with the face,
the Watch stack's fps, the face's idle redraws and the backdrop's PSRAM, so the Mac's copy reads them
without serial (it resets the keychain)."""
import unittest
from pathlib import Path

M = Path(__file__).resolve().parents[2] / "firmware" / "main"


class UseLog(unittest.TestCase):
    def test_in_the_build(self):
        self.assertIn('"use_log.c"', (M / "CMakeLists.txt").read_text())
        self.assertIn("bool use_log_take(char *out, size_t n);", (M / "use_log.h").read_text())

    def test_main_writes_them_to_battery_log(self):
        self.assertIn("while (use_log_take(u, sizeof(u))) batlog(u);", (M / "main.c").read_text())

    def test_watch_face_lines(self):
        hw = (M / "home_watch.c").read_text()
        for s in ('use_log("homewatch stack %s: %.1f fps', 'use_log("face idle: %d redraws in the last minute%s; internal free',
                  'use_log("backdrop up; PSRAM free %u KB'):
            self.assertIn(s, hw)

    def test_sheets_tagged_with_the_face(self):
        nav = (M / "nav.c").read_text()
        self.assertIn('use_log("sheet %s on %s: %.1f fps', nav)
        self.assertIn('home_watch_on() ? "watch" : "pals"', nav)
        self.assertIn("sheet_meas_begin(s_drag == DRAG_CHAT ? SHEET_CHAT : SHEET_TRAY);", nav)
        self.assertIn("sheet_meas_end(obj == &s_v[SHEET_TRAY] ? SHEET_TRAY : SHEET_CHAT);", nav)


if __name__ == "__main__":
    unittest.main()


class SheetLinesOnEveryHome(unittest.TestCase):
    """19 Dec: UI v2 logged no sheet fps lines (the Chat tile opens with no drag), so a speed A/B had nothing to
    compare. A tap-open is measured from the settle, and the line names the UI v2 home."""
    def test_tap_open_measured_and_v2_named(self):
        nav = (M / "nav.c").read_text()
        sv = nav[nav.index("static void settle_v(int which, bool open, float v_open)"):]
        sv = sv[:sv.index("\n}\n")]
        self.assertLess(sv.index("if (s_sm_which != which) sheet_meas_begin(which);"), sv.index("sheet_meas_release(which);"))
        self.assertIn('voicechat_on() ? "v2" : home_watch_on() ? "watch" : "pals"', nav)
