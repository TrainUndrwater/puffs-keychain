"""Battery log by day (27 Dec): battery-days/puffs-battery-YYYY-MM-DD.log beside the unchanged puffs-battery.log."""
import os
import shutil
import stat
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import puffs_sync  # noqa: E402

DAY1 = ("2026-12-27 23:58:00 +100s card: a\n"
        "2026-12-27 23:59:59 +219s card: b\n")
DAY2 = ("2026-12-28 00:00:01 +221s card: c\n"
        "2026-12-28 00:01:00 +280s card: d\n")
BOOT = ("2026-12-28 08:05:52 +0s boot (wake reason 0) build abc123\n"   # UTC: 00:05 LA on the 28th
        "2026-12-28 08:05:52 +0s reset reason poweron (1)\n"
        "- +0s settings rest both\n")


class BatteryDaysTest(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.log = self.tmp / "puffs-battery.log"
        self.days = self.tmp / "battery-days"
        puffs_sync._day_seen.clear()
        puffs_sync._day_held.clear()

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def day(self, d):
        p = self.days / f"puffs-battery-{d}.log"
        return p.read_text().splitlines() if p.exists() else []

    def test_same_log_sent_twice(self):
        self.assertTrue(puffs_sync.append_battery_log((DAY1).encode(), self.log))
        self.assertTrue(puffs_sync.append_battery_log((DAY1).encode(), self.log))
        self.assertEqual(puffs_sync.file_battery_days(DAY1, self.days), {"2026-12-27": 0})
        self.assertEqual(len(self.day("2026-12-27")), 2)
        self.assertEqual(self.log.read_text(), DAY1)   # the main copy behaves as before

    def test_dedupe_survives_restart_and_edits(self):
        puffs_sync.file_battery_days(DAY1, self.days)
        puffs_sync._day_seen.clear()   # a new bridge process: rebuilt from disk
        puffs_sync.file_battery_days(DAY1 + DAY2, self.days)
        self.assertEqual(len(self.day("2026-12-27")), 2)
        self.assertEqual(len(self.day("2026-12-28")), 2)

    def test_across_midnight(self):
        added = puffs_sync.file_battery_days(DAY1 + DAY2, self.days)
        self.assertEqual(added, {"2026-12-27": 2, "2026-12-28": 2})
        self.assertTrue(self.day("2026-12-27")[-1].endswith("card: b"))
        self.assertTrue(self.day("2026-12-28")[0].endswith("card: c"))

    def test_boot_and_dash_lines_go_with_next_line(self):
        text = DAY1 + BOOT + "2026-12-28 00:06:00 +8s card: after boot\n"
        puffs_sync.file_battery_days(text, self.days)
        self.assertEqual(len(self.day("2026-12-27")), 2)
        d2 = self.day("2026-12-28")
        self.assertEqual(d2, BOOT.splitlines() + ["2026-12-28 00:06:00 +8s card: after boot"])

    def test_trailing_undated_lines_wait_for_next_batch(self):
        puffs_sync.file_battery_days(DAY1 + BOOT, self.days)
        self.assertEqual(self.day("2026-12-28"), [])
        puffs_sync.file_battery_days("2026-12-28 00:06:00 +8s card: x\n", self.days)
        self.assertEqual(self.day("2026-12-28")[:3], BOOT.splitlines())
        # the 30-minute copy resends everything: nothing twice
        puffs_sync.file_battery_days(DAY1 + BOOT + "2026-12-28 00:06:00 +8s card: x\n", self.days)
        self.assertEqual(len(self.day("2026-12-28")), 4)

    def test_two_boots_same_dash_line_both_kept_once(self):
        b1 = "- +0s settings rest both\n2026-12-27 10:00:00 +5s card: one\n"
        b2 = "- +0s settings rest both\n2026-12-27 11:00:00 +5s card: two\n"
        puffs_sync.file_battery_days(b1 + b2, self.days)
        puffs_sync.file_battery_days(b1 + b2, self.days)
        self.assertEqual(len(self.day("2026-12-27")), 4)

    def test_partial_last_line_skipped(self):
        puffs_sync.file_battery_days(DAY1 + "2026-12-28 00:00:01 +221s car", self.days)
        self.assertEqual(self.day("2026-12-28"), [])

    def test_over_the_limit_removes_oldest_keeps_raw(self):
        self.days.mkdir()
        raw = self.days / "raw-2026-01-01-0000.log"
        raw.write_text("x" * 5000)
        for i in range(1, 6):
            (self.days / f"puffs-battery-2026-02-0{i}.log").write_text("y" * 1000)
        gone = puffs_sync.prune_battery_days(self.days, keep=3, max_bytes=10 ** 9)
        self.assertEqual([p.name for p in gone], ["puffs-battery-2026-02-01.log", "puffs-battery-2026-02-02.log"])
        gone = puffs_sync.prune_battery_days(self.days, keep=60, max_bytes=2000)
        self.assertEqual([p.name for p in gone], ["puffs-battery-2026-02-03.log"])
        self.assertTrue(raw.exists())
        self.assertEqual(sorted(p.name for p in self.days.iterdir()),
                         ["puffs-battery-2026-02-04.log", "puffs-battery-2026-02-05.log", raw.name])

    def test_limit_applied_when_filing(self):
        self.days.mkdir()
        (self.days / "raw-2026-01-01-0000.log").write_text("r\n")
        text = "".join(f"2026-0{1 + i // 28}-{1 + i % 28:02d} 10:00:00 +5s card: {i}\n" for i in range(65))
        puffs_sync.file_battery_days(text, self.days)
        names = sorted(p.name for p in self.days.glob("puffs-battery-*.log"))
        self.assertEqual(len(names), 60)
        self.assertEqual(names[0], "puffs-battery-2026-01-06.log")
        self.assertTrue((self.days / "raw-2026-01-01-0000.log").exists())

    def test_dst_change_day(self):
        # 8 Mar 2026: 02:00 PST jumps to 03:00 PDT; local stamps file by their own date
        text = "2026-03-08 01:59:59 +50s card: before\n2026-03-08 03:00:01 +52s card: after\n"
        puffs_sync.file_battery_days(text, self.days)
        self.assertEqual(len(self.day("2026-03-08")), 2)
        # a boot block nothing follows (seeding) goes by its UTC stamp in Pacific time:
        # 07:30 UTC on the 9th is 00:30 PDT on the 9th (it would be the 8th under PST)
        late = "2026-03-09 07:30:00 +0s boot (wake reason 0) build abc\n"
        raw = self.tmp / "raw.log"
        raw.write_text(text + late)
        puffs_sync._day_seen.clear()
        added = puffs_sync.seed_battery_days(raw, self.days)
        self.assertEqual(added, {"2026-03-08": 0, "2026-03-09": 1})
        # and in winter the same clock time is still the previous day
        self.assertEqual(puffs_sync._utc_line_day("2026-01-09 07:30:00 +0s boot"), "2026-01-08")

    def test_files_0600_and_dir_created(self):
        puffs_sync.file_battery_days(DAY1, self.days)
        p = self.days / "puffs-battery-2026-12-27.log"
        self.assertEqual(stat.S_IMODE(p.stat().st_mode), 0o600)

    def test_failure_never_stops_the_main_copy(self):
        self.days.write_text("not a folder")   # mkdir fails
        with mock.patch.object(puffs_sync, "log") as log:
            self.assertTrue(puffs_sync.append_battery_log(DAY1.encode(), self.log))
        self.assertEqual(self.log.read_text(), DAY1)
        self.assertIn("WARNING battery days", log.call_args[0][0])
        with mock.patch.object(puffs_sync, "file_battery_days", side_effect=OSError(28, "No space left")), \
                mock.patch.object(puffs_sync, "log"):
            self.assertTrue(puffs_sync.append_battery_log(DAY2.encode(), self.log))
        self.assertEqual(self.log.read_text(), DAY1 + DAY2)

    def test_fetch_files_days_and_survives_failure(self):
        class Dev:
            def __init__(self, *a, **k):
                pass

            def download(self, name, dest):
                if name == "battery.log.old":
                    import urllib.error
                    raise urllib.error.HTTPError("u", 404, "no", {}, None)
                Path(dest).write_text(DAY1 + DAY2)
        cfg = {"device": "x", "token": "t"}
        with mock.patch.object(puffs_sync, "Device", Dev), mock.patch.object(puffs_sync, "BATTERY_LOG", self.log):
            self.assertEqual(puffs_sync.fetch_battery_log(cfg), self.log)
            self.assertEqual(len(self.day("2026-12-28")), 2)
            with mock.patch.object(puffs_sync, "file_battery_days", side_effect=ValueError("bad line")), \
                    mock.patch.object(puffs_sync, "log"):
                self.assertEqual(puffs_sync.fetch_battery_log(cfg), self.log)
        self.assertEqual(self.log.read_text(), DAY1 + DAY2)

    def test_seed_cli(self):
        raw = self.tmp / "raw.log"
        raw.write_text(DAY1 + BOOT + DAY2)
        with mock.patch("builtins.print"):
            self.assertEqual(puffs_sync.main(["--seed-days", str(raw), "--days-dir", str(self.days)]), 0)
        self.assertEqual(len(self.day("2026-12-28")), 5)


if __name__ == "__main__":
    unittest.main()
