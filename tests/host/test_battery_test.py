"""Battery test (owner, 17 Dec 6:02 PM): rest shows only the Z's for now (a switch makes it the dot
only), battery.log gets a line a minute plus every wake and rest, Wi-Fi off while resting is a
switch left off, and tools/battery_report.py gives % per hour per stage."""
import importlib.util
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
M = ROOT / "firmware" / "main"


class BatteryTest(unittest.TestCase):
    def test_switches(self):
        k = (M / "Kconfig.projbuild").read_text()
        i = k.index("choice PUFFS_REST_MODE")
        self.assertIn("default PUFFS_REST_BOTH", k[i:i + 200])   # owner, 18 Dec 9:10 AM
        d = k.index("config PUFFS_BATTERY_DEEP_SLEEP")
        self.assertIn("default n", k[d:d + 300])   # no deep sleep after a long rest (6:19 PM)
        m = (M / "main.c").read_text()
        self.assertIn("bool dozed_long = REST_DEEP_SLEEP && s_screen != SCREEN_AWAKE", m)
        self.assertIn("batt_pct >= 0 && batt_pct <= REST_SLEEP_PCT", m)   # the floor: never run flat
        self.assertIn("#define REST_SLEEP_PCT 10 ", m)   # resting deep sleep at 10 % (owner 19 Dec 2:21 PM)
        self.assertIn("batlog(\"power off (low battery)\");", m)   # the 3.3 V clean power-off stays
        self.assertIn("        if (on_battery && MILESTONE >= 1 && talk == TALK_IDLE &&", m)   # ...even with deep sleep off
        self.assertIn('"settings rest %s deepsleep %d wifioff %d ble %d"', m)
        j = k.index("config PUFFS_REST_WIFI_OFF")
        self.assertIn("default n", k[j:j + 200])

    def test_rest_follows_the_switch(self):
        m = (M / "main.c").read_text()
        self.assertIn("if (REST_ONLY == 1 || !s_on_battery) {", m)
        self.assertIn("if ((REST_ONLY == 2 || cam_dot) && s_on_battery) {   // the dot only (battery test), or back to the dot; never on the charger", m)
        self.assertIn("} else if (REST_ONLY == 0 && s_on_battery && s_screen == SCREEN_DOZING", m)
        self.assertIn("cam_rest_wifi(!p.usb, stage, quiet, REST_WIFI_OFF)", m)

    def test_log_lines(self):
        m = (M / "main.c").read_text()
        for s in ('"tick %d%% %dmV usb %d chg %d stage %s wifi %d rssi %d cpu %d bright %d mic %d amp %d iram %u low %u blk %u ble %s psram %u pblk %u nap %u taps %u mstk %u"',
                  'batlog("wake");', 'batlog("rest: zzz");', 'batlog("rest: dot");',
                  'if (now_ms() - s_batlog_flushed >= 300000) batlog_flush();',
                  'storage_append("battery.log", s_batlog);'):
            self.assertIn(s, m)
        self.assertEqual(m.count("batlog_flush();\n"), 6)   # 5-minute, full buffer, deep sleep, power off, Wi-Fi flash restart, push to the Mac

    def test_log_comes_off_the_keychain(self):
        c = (M / "sync.c").read_text()
        self.assertIn('if (!strcmp(n, "battery.log") || !strcmp(n, "battery.log.old")) return n;', c)
        b = (ROOT / "companion" / "puffs_bridge.py").read_text()
        self.assertIn("puffs_sync.fetch_battery_log(cfg)", b)
        self.assertIn('name="battery-log"', b)
        self.assertIn('if "--fetch" in argv:', (ROOT / "tools" / "battery_report.py").read_text())

    def test_report(self):
        spec = importlib.util.spec_from_file_location("battery_report", ROOT / "tools" / "battery_report.py")
        br = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(br)
        lines = []
        for i in range(61):   # an hour of Z's, 6 % and 60 mV
            lines.append(f"2026-12-18 10:{i:02d}:00 +{i*60}s tick {90 - i // 10}% {4000 - i}mV usb 0 chg 0 stage zzz wifi 1 rssi -50 cpu 160 bright 56"
                         if i < 60 else f"2026-12-18 11:00:00 +3600s tick 84% 3940mV usb 0 chg 0 stage zzz wifi 1 rssi -50 cpu 160 bright 56")
        lines.append("2026-12-18 11:00:30 +3630s deep sleep (dozed long)")
        lines.append("2026-12-18 13:00:00 +1s boot (wake reason 1)")
        lines.append("2026-12-18 13:01:00 +60s tick 82% 3920mV usb 0 chg 0 stage awake wifi 1 rssi -50 cpu 160 bright 70")
        with tempfile.NamedTemporaryFile("w", suffix=".log", delete=False) as f:
            f.write("\n".join(lines) + "\n")
        per = br.report(br.read([f.name]))
        self.assertAlmostEqual(per["zzz"][0], 3600)
        self.assertEqual(per["zzz"][1], 6)
        self.assertEqual(per["deep sleep"][1], 2)


if __name__ == "__main__":
    unittest.main()
