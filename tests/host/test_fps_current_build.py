"""Real-use fps, current build only, and the Messages speed-up (owner, 19 Dec 11:38-11:42 AM: mine the
usage logs and fix the slow screens without asking).

- Retired screens never top the list: the honeycomb switcher's ~10 fps lines (reverted 18 Dec 8:37 PM)
  ranked first after it was gone. Only screens seen on the newest build are ranked.
- The build is on every boot line, so a USB flash starts a new build too.
- Messages on the Pals home (21-39 fps in real use): the pads are set only when they change, the
  gradient bands are remembered, and the line says open/close, settle fps, first-frame ms and rows."""
import importlib.util
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("fps_report", ROOT / "tools" / "fps_report.py")
fr = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fr)
FW = ROOT / "firmware" / "main"
NAV = (FW / "nav.c").read_text()
BD = (FW / "ui_backdrop.c").read_text()
MAIN = (FW / "main.c").read_text()

LOG = """2026-12-18 20:12:02 +769s switcher grid drag: 10 fps (14 frames)
2026-12-18 20:12:06 +773s switcher grid drag: 9 fps (14 frames)
2026-12-18 21:35:12 +933s sheet messages on pals: 25.1 fps (13 frames in 518 ms, max 34 ms)
2026-12-19 10:42:02 +10s ota: new build 8ec35e7 in ota_1, checking it stays up
2026-12-19 10:43:00 +60s sheet messages on pals: 30.0 fps (16 frames in 533 ms, max 30 ms)
2026-12-19 10:43:05 +65s sheet drawer on pals: 40.0 fps (20 frames in 500 ms, max 24 ms)
2026-12-19 12:00:00 +0s boot (wake reason 0) build 1234abcd
2026-12-19 12:01:00 +60s sheet messages on pals: 36.0 fps (18 frames in 500 ms, max 30 ms; open, settle 41.5 fps, first 3 ms, 12 rows)
""".splitlines()


def run(lines, brief=False):
    last = {}
    seen, order = fr.parse(lines, last)
    return fr.report(seen, order, brief=brief, last=last)


class CurrentBuild(unittest.TestCase):
    def test_retired_screens_not_ranked(self):
        out = run(LOG)
        ranked = out.split("not seen on this build")[0]
        self.assertNotIn("switcher grid drag", ranked)
        self.assertIn("switcher grid drag: last seen 2026-12-18 20:12 (build before)", out)
        self.assertIn("sheet drawer on pals: last seen 2026-12-19 10:43 (build 8ec35e7)", out)

    def test_boot_line_starts_a_build(self):
        seen, order = fr.parse(LOG)
        self.assertEqual(order[-1], "1234abc")
        self.assertEqual(seen[("sheet messages on pals", "1234abc")], [36.0])

    def test_settle_is_its_own_row(self):
        seen, _ = fr.parse(LOG)
        self.assertEqual(seen[("sheet messages on pals (settle)", "1234abc")], [41.5])

    def test_brief_counts_what_it_leaves_out(self):
        out = run(LOG, brief=True)
        self.assertNotIn("switcher", out)
        self.assertRegex(out, r"\(\d+ screen\(s\) not seen on this build: not ranked\)")

    def test_just_flashed_build_falls_back(self):
        out = run(LOG + ["2026-12-19 13:00:00 +0s boot (wake reason 0) build 9999fff"])
        self.assertIn("1234abc, the newest with timings (none yet on 9999fff)", out)
        self.assertIn("sheet messages on pals: 36 fps", out)

    def test_old_lines_without_extras_still_parse(self):
        seen, _ = fr.parse(LOG)
        self.assertEqual(seen[("sheet messages on pals", "before")], [25.1])


class MessagesSpeed(unittest.TestCase):
    def test_boot_line_has_the_build(self):
        self.assertIn('"boot (wake reason %d) build %.32s", (int)woke, esp_app_get_description()->version', MAIN)
        self.assertTrue(fr.BUILD.search("2026-12-19 12:00:00 +0s boot (wake reason 0) build f2eb965"))

    def test_pads_only_when_they_change(self):
        f = NAV[NAV.index("static void chat_pads_bottom(void)"):]
        f = f[:f.index("\n}\n")]
        self.assertIn("if (lv_obj_get_style_pad_top(s_chat_list, 0) != top)", f)
        self.assertIn("if (moved) lv_obj_update_layout(s_chat_list);", f)
        self.assertNotIn("lv_obj_set_style_pad_top(s_chat_list, CHAT_PAD_TOP_MIN, 0);", f)   # the old reset every open

    def test_bands_remembered(self):
        self.assertIn("b->col[0] == tl && b->col[1] == tr && b->col[2] == bot) return true;", BD)
        self.assertIn("b->col[0] = tl; b->col[1] = tr; b->col[2] = bot;", BD)
        self.assertIn("ui_backdrop_set((ui_backdrop_t *)c, PUFFS_PURPLE_TL, PUFFS_PURPLE_TR, PUFFS_PURPLE_B, floor)", NAV)   # one purple: remembered while held

    def test_sheet_line_splits_the_gesture(self):
        self.assertIn("settle %.1f fps, first %d ms, %d rows)", NAV)
        self.assertIn("sheet_meas_release(which);", NAV)
        self.assertTrue(re.search(r"sheet %s on %s: %\.1f fps \(", NAV))   # the label fps_report reads is unchanged


if __name__ == "__main__":
    unittest.main()
