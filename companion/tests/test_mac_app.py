"""The Puffs menu bar app (18 Dec, person: start, stop, restart and switch
features from the Mac, in place of tools/bridge.sh): its config helper, the
bridge's /health details, and the app's presence."""
import json, os, stat, subprocess, sys, tempfile, unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import puffs_config
import puffs_bridge
import puffs_away


class ConfigHelper(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.TemporaryDirectory()
        self.path = Path(self.d.name) / "config.json"
        self.path.write_text(json.dumps({"token": "x" * 20, "away_key": "k" * 40, "sonos": True,
                                         "cameras": {"enabled": True, "project": "p"}, "zz": 1}, indent=2))
        os.chmod(self.path, 0o600)

    def tearDown(self):
        self.d.cleanup()

    def cli(self, *args):
        env = dict(os.environ, PUFFS_CONFIG=str(self.path))
        return subprocess.run([sys.executable, str(ROOT / "tools/puffs_config.py"), *args],
                              capture_output=True, text=True, env=env)

    def test_get_reports_switches_without_secrets(self):
        r = self.cli("get")
        out = json.loads(r.stdout)
        self.assertEqual(out, {"cameras": True, "watch": True, "sonos": True, "long_jobs": False, "away": True,
                               "live_voice": False, "voice_personal": False, "voice_private": False,
                               "voice_cameras": False, "gpt_pictures": False, "notes_on_puffs": True,
                               "away_set": True, "cameras_set": True, "tts": "say"})
        self.assertNotIn("k" * 40, r.stdout)
        self.assertNotIn("x" * 20, r.stdout)

    def test_set_changes_only_that_switch(self):
        r = self.cli("set", "cameras", "off")
        self.assertEqual(r.returncode, 0, r.stderr)
        cfg = json.loads(self.path.read_text())
        self.assertEqual(cfg["cameras"], {"enabled": False, "project": "p"})
        self.assertEqual(list(cfg), ["token", "away_key", "sonos", "cameras", "zz"])   # order kept
        self.assertEqual(stat.S_IMODE(self.path.stat().st_mode), 0o600)
        backup = self.path.with_name("config.json.before-mac-app")
        self.assertTrue(json.loads(backup.read_text())["cameras"]["enabled"])
        self.cli("set", "away", "off")   # the backup is the file from before the first change
        self.assertTrue(json.loads(backup.read_text())["cameras"]["enabled"])
        self.assertIs(json.loads(self.path.read_text())["away"], False)
        self.assertEqual(json.loads(self.path.read_text())["away_key"], "k" * 40)   # key kept

    def test_unknown_switch_or_value_is_refused(self):
        self.assertEqual(self.cli("set", "token", "off").returncode, 2)
        self.assertEqual(self.cli("set", "sonos", "maybe").returncode, 2)
        self.assertEqual(json.loads(self.path.read_text())["token"], "x" * 20)


class BridgeSide(unittest.TestCase):
    def test_features_reports_what_runs(self):
        class Cams:
            class google: _names = {"a": "Driveway", "b": "Yard"}
            muted_until = 0
        class Sonos: zones = [1, 2, 3]
        f = puffs_bridge.features({"brain": "api", "tools": True, "away_key": "k" * 40, "away": False},
                                  watcher=object(), sonos=Sonos(), cameras=Cams())
        self.assertEqual(f["cameras"], {"count": 2, "paused_min": 0})
        self.assertEqual(f["sonos"], {"rooms": 3})
        self.assertTrue(f["watch"]) ; self.assertIs(f["long_jobs"], False); self.assertFalse(f["away"])
        off = puffs_bridge.features({"brain": "api", "tools": True})
        self.assertIsNone(off["cameras"]); self.assertIsNone(off["sonos"]); self.assertFalse(off["watch"])

    def test_away_switch_off_keeps_port_closed(self):
        logs = []
        self.assertIsNone(puffs_away.start({"away_key": "k" * 40, "away": False}, None, logs.append))
        self.assertIn("switched off", logs[0])

    def test_health_carries_keychain_and_features(self):
        src = Path(puffs_bridge.__file__).read_text()
        self.assertIn('"keychain_s":', src)
        self.assertIn('"features": features(cfg, watcher, sonos, cameras)', src)

    def test_chatterbox_can_be_unloaded_on_request(self):
        src = (ROOT / "companion/chatterbox_server.py").read_text()
        self.assertIn('if path == "/unload":', src)


class AppPresence(unittest.TestCase):
    def test_app_sources_and_build(self):
        swift = (ROOT / "mac/PuffsBar/Sources/PuffsBar/Bridge.swift").read_text()
        for needle in ("/health", "puffs_config.py", '"disable"', "SIGTERM",
                       "userStopped", "/usr/bin/caffeinate", "/camera/pause", "/unload"):
            self.assertIn(needle, swift)
        build = (ROOT / "mac/build.sh").read_text()
        for needle in ("LSUIElement", "NSLocalNetworkUsageDescription", "PuffsRepo", "codesign --force --sign -", "CFBundleIconFile", "iconutil -c icns"):
            self.assertIn(needle, build)
        self.assertIn('launchctl enable "$DOMAIN/$LABEL"', (ROOT / "tools/bridge.sh").read_text())
        # the app icon (18 Dec): 1024 px for every size iconutil makes. Read from the PNG header,
        # not PIL: preflash runs this with a Python that has no PIL
        head = (ROOT / "mac/AppIcon.png").read_bytes()[:24]
        self.assertEqual(head[:8], b"\x89PNG\r\n\x1a\n")
        self.assertEqual((int.from_bytes(head[16:20], "big"), int.from_bytes(head[20:24], "big")), (1024, 1024))


class BridgeComesBackAwake(unittest.TestCase):
    """a TERMed bridge took its caffeinate with it, the idle Mac slept at once, and the bridge came
    back only at the next dark wake, 7.5 min later. PuffsBar now holds the Mac awake and relaunches in about 2 s."""
    def test_presence(self):
        s = (ROOT / "mac/PuffsBar/Sources/PuffsBar/Bridge.swift").read_text()
        self.assertIn("beginActivity(options: [.idleSystemSleepDisabled, .userInitiated]", s)
        self.assertIn("self.relaunchAfterExit()", s)
        self.assertIn("guard !userStopped && !busy else { return }", s)
        self.assertIn('let awake = holdAwake("restarting the Puffs bridge")', s)
        self.assertIn("try? await Task.sleep(nanoseconds: 2_000_000_000)", s)


class Cleanup(unittest.TestCase):
    """26 Dec evaluation: numbers the app showed wrong, and checks that ran all day for nothing."""
    APP = ROOT / "mac/PuffsBar/Sources/PuffsBar"

    def spend(self, **cfg):
        import puffs_llm
        month = lambda usd, limit: type("M", (), {"spent": lambda s: usd, "monthly_usd": limit})()
        brain = type("B", (), {"budget": month(1.2, 5.0), "openai_budget": month(0.0, 15.0)})()
        was = puffs_llm._cfg, puffs_llm._ledger
        puffs_llm.use(cfg, month(5.02, 15.0))
        try:
            return puffs_bridge.provider_month_usd(cfg, brain), puffs_bridge.month_usd(cfg, brain)
        finally:
            puffs_llm._cfg, puffs_llm._ledger = was

    def test_openai_spending_is_the_count_the_limit_goes_by(self):
        by, now = self.spend(brain="api", provider="gpt")
        self.assertEqual(by, {"claude": [1.2, 5.0], "openai": [5.02, 15.0]})
        self.assertEqual(now, [5.02, 15.0])
        self.assertEqual(self.spend(brain="api")[1], [1.2, 5.0])
        self.assertEqual(self.spend(brain="openai")[0]["openai"], [0.0, 15.0])   # the experiment's own count

    def test_camera_names_are_asked_for_before_the_first_event(self):
        import puffs_cameras
        asked = []
        class Stop(BaseException): pass
        class Google:
            def device_name(self, name): asked.append("names")
            def pull(self): asked.append("pull"); raise Stop
        cams = puffs_cameras.Cameras.__new__(puffs_cameras.Cameras)
        cams.google = Google()
        with self.assertRaises(Stop):
            cams._loop()
        self.assertEqual(asked, ["names", "pull"])

    def test_app_looks_rarely_when_closed_and_scans_for_nothing(self):
        b, link = (self.APP / "Bridge.swift").read_text(), (self.APP / "KeychainLink.swift").read_text()
        self.assertIn("closedEvery: TimeInterval = 60", b)
        self.assertNotIn("repeats: true", b)
        self.assertIn("if panelIsOpen { voice = await chatterboxStatus() }", b)
        self.assertLess(link.index("guard on else { return }"), link.index("central = CBCentralManager("))

    def test_a_stuck_bridge_is_restarted_once_and_leaves_its_stacks(self):
        b = (self.APP / "Bridge.swift").read_text()
        self.assertIn("guard misses >= 3, !busy, !userStopped", b)
        self.assertIn("timeIntervalSince(lastStuck) > 600", b)
        self.assertLess(b.index("kill(pid, SIGUSR1)"), b.index("await killBridge()\n        await launch()"))


if __name__ == "__main__":
    unittest.main()
