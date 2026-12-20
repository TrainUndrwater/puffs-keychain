"""Real-use fps from battery.log (owner, 19 Dec 11:38-11:39 AM: mine the usage logs, proactively):
tools/fps_report.py groups each timed screen by build and flags real changes; preflash prints it."""
import importlib.util
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("fps_report", ROOT / "tools" / "fps_report.py")
fr = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fr)

LOG = """2026-12-19 07:53:29 +33580s sheet messages on pals: 35.0 fps (18 frames in 515 ms, max 35 ms)
2026-12-19 07:53:31 +33582s sheet messages on pals: 37.0 fps (18 frames in 515 ms, max 35 ms)
2026-12-19 07:53:33 +33584s sheet messages on pals: 36.0 fps (18 frames in 515 ms, max 35 ms)
2026-12-19 08:00:00 +1s tick 100% 4022mV usb 0
2026-12-19 11:05:13 +10s ota: new build 37973bc in ota_1, checking it stays up
2026-12-19 11:17:47 +763s sheet messages on pals: 28.2 fps (16 frames in 568 ms, max 55 ms)
2026-12-19 11:18:47 +800s sheet messages on pals: 29.0 fps (16 frames in 568 ms, max 55 ms)
2026-12-19 11:19:47 +860s sheet messages on pals: 27.0 fps (16 frames in 568 ms, max 55 ms)
2026-12-19 11:20:00 +870s vstrip: 58 fps (100 frames in 1.7 s)
""".splitlines()


class FpsReport(unittest.TestCase):
    def test_grouped_per_build(self):
        seen, order = fr.parse(LOG)
        self.assertEqual(order, ["before", "37973bc"])
        self.assertEqual(seen[("sheet messages on pals", "before")], [35.0, 37.0, 36.0])
        self.assertEqual(seen[("vstrip", "37973bc")], [58.0])

    def test_flags_a_real_drop(self):
        f = fr.flags(*fr.parse(LOG))
        self.assertEqual([(x[0], round(x[3]), round(x[4])) for x in f], [("sheet messages on pals", 36, 28)])
        self.assertIn("SLOWER", fr.report(*fr.parse(LOG)))

    def test_one_open_is_not_a_change(self):
        self.assertEqual(fr.flags(*fr.parse(LOG[:3] + LOG[4:6])), [])

    def test_empty_log(self):
        self.assertIn("nothing timed", fr.report(*fr.parse([])))

    def test_preflash_prints_it_never_fails(self):
        self.assertIn("python3 tools/fps_report.py --brief 2>/dev/null || true", (ROOT / "tools" / "preflash.sh").read_text())
