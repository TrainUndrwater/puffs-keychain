"""Real-use fps from battery.log (owner, 19 Dec 11:38-11:39 AM: mine the usage logs, proactively):
tools/fps_report.py groups each timed screen by build and flags real changes; preflash prints it."""
import json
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


class Buzzes(unittest.TestCase):
    """Owner, 20 Dec 7:43 PM: watch the haptic logs as well as fps."""

    def test_reads_what_the_keychain_writes(self):
        import re
        m = (ROOT / "firmware/main/main.c").read_text()
        h = (ROOT / "firmware/main/haptic.c").read_text()
        fmt = re.search(r'"(buzz: %u named[^"]+)"', m).group(1)
        self.assertTrue(fr.BUZZ.search(re.sub(r"%[ud]", "7", fmt)))   # the firmware's own line, not a copy of it
        self.assertIn('"buzz %s: %.15s %d/%d, want %d ms took %d ms, str %d ev 0x%02x; I2C', h)
        lines = ["2026-12-20 20:00:00 +10s ota: new build aaaaaaa in ota_0, checking it stays up",
                 "2026-12-20 20:01:00 +70s tick 90% nap 0 taps 12",
                 "2026-12-20 20:01:00 +70s buzz: 3 named, 0 cut, 0 slow, 0 fault, 1 skipped, 0 dropped, tap 18-21 ms, str 60",
                 "2026-12-20 20:02:00 +130s buzz cut short: warning 2/5, want 40 ms took 12 ms, str 60 ev 0x00",
                 "2026-12-20 20:02:01 +131s buzz: 1 named, 1 cut, 0 slow, 0 fault, 0 skipped, 0 dropped, tap 17-30 ms, str 60"]
        ok = fr.buzz_report(lines[:3])
        self.assertIn("vibration on aaaaaaa: fine: 12 taps and ticks, 3 others", ok)
        bad = fr.buzz_report(lines)
        self.assertIn("CHECK", bad)
        self.assertIn("1 cut short", bad)
        self.assertIn("a tap's buzz 17-30 ms, strength 60", bad)
        self.assertIn("buzz cut short: warning 2/5", bad)
        self.assertEqual(fr.buzz_report([]), "vibration: nothing in the log yet")


class LiveCalls(unittest.TestCase):
    LOG = """2026-12-21 11:00:00 +10s ota: new build abc1234 in ota_1, checking it stays up
2026-12-21 11:05:00 +300s live mem: from 61, open 48/31 connect 40/27 talk 12/9 close 30/20, after 60 KB, psram low 700
2026-12-21 11:05:00 +300s live call: from talk, offer 300 mac 400 answer 1200 up 1500 sound 2400 ms, lasted 61 s
2026-12-21 11:05:00 +300s live end: gaps 3, lost 0 ms, cut-ins 2, hung up
2026-12-21 11:09:00 +540s live call: from talk, offer 300 mac 0 answer 0 up 0 sound 0 ms, lasted 9 s
2026-12-21 11:09:00 +540s live end: gaps 0, lost 0 ms, cut-ins 0, Your Mac isn't answering. Is it on?
""".splitlines()

    def test_calls_are_read_and_the_bad_ones_flagged(self):
        a, b = fr.live_calls(self.LOG)
        self.assertEqual((a["sound"], a["secs"], a["low"], a["blk"], a["cuts"], a["why"]), (2400, 61, 12, 9, 2, "hung up"))
        self.assertEqual((b["sound"], b["low"]), (0, None))
        r = fr.live_report(self.LOG)
        self.assertIn("CHECK: 2 calls, 70 s, first sound after 2.4 s, internal memory down to 12 KB", r)
        self.assertIn("none in the log", fr.live_report([]))

    def test_the_macs_cost_is_matched_by_time(self):
        r = fr.live_report(self.LOG, records=['{"at": "2026-12-21T11:05:03-08:00", "usd": 0.07}', "broken"])
        self.assertIn("about $0.07", r)


class OpenAIsOwnNumbers(unittest.TestCase):
    def test_what_is_flagged(self):
        call = {"at": "2026-12-21T12:20:00-08:00", "requests": [
            {"for": "start", "req": "a", "status": 200, "ms": 400, "openai_ms": 300, "limits": {"limit_requests": 100, "remaining_requests": 60}},
            {"for": "hangup", "req": "b", "status": 429, "ms": 90, "openai_ms": None, "limits": {}, "error": "rate_limit_exceeded"}],
            "lookups": [{"requests": [{"for": "answer", "req": "c", "status": 200, "ms": 3000, "openai_ms": 1200, "limits": {}}]}],
            "error_events": [{"code": "", "type": "server_error"}]}
        ask = {"at": "2026-12-21T12:21:00-08:00", "model": "m", "req": "d", "status": 200, "ms": 50, "openai_ms": 40,
               "limits": {"limit_tokens": 1000, "remaining_tokens": 99, "reset_tokens": "6m0s"}}
        r = fr.openai_report([json.dumps(call), "broken"], [json.dumps(ask), "[]"])
        self.assertIn("CHECK: 4, 4 to look at", r)
        for x in ("server_error", "hangup: over the rate limit (429), error rate_limit_exceeded (b)", "1800 ms on the network (c)",
                  "tokens nearly used up, 99 of 1000 left (d)"):
            self.assertIn(x, r)
        self.assertNotIn("(a)", r)
        self.assertIn("none in the log", fr.openai_report())
