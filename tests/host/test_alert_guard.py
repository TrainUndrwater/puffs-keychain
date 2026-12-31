"""A test step never hides a real alert (28 Dec): tools/alert_guard.py and everything that sends through it."""
import datetime, http.server, pathlib, subprocess, sys, tempfile, threading, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import alert_guard  # noqa: E402

NOW = datetime.datetime(2026, 12, 28, 8, 15, 40)


def line(t, what):
    return f"[{t:%Y-%m-%d %H:%M:%S}] watch: {what}\n"


class Guard(unittest.TestCase):
    def hold(self, text):
        f = pathlib.Path(tempfile.mkdtemp()) / "log"
        f.write_text(text)
        return alert_guard.hold(NOW, f)

    def test_a_fresh_alert_holds(self):
        t = NOW - datetime.timedelta(seconds=7)
        for what in ("camera alert: 1. Test camera: Person", "watch hit: 'a' -> 'b'", "checked: 3 new, 1 need you, 0 watch hits, 11 waiting",
                     "checked: 3 new, 0 need you, 2 watch hits, 11 waiting"):
            self.assertIn("08:15:33", self.hold(line(t, what) + line(NOW, "checked: 0 new, 0 need you, 0 watch hits, 11 waiting")), what)

    def test_quiet_old_or_missing_does_not(self):
        self.assertIsNone(self.hold(line(NOW, "checked: 5 new, 0 need you, 0 watch hits, 11 waiting")))
        self.assertIsNone(self.hold(line(NOW - datetime.timedelta(seconds=61), "camera alert: x: y")))
        self.assertIsNone(self.hold(""))
        self.assertIsNone(alert_guard.hold(NOW, pathlib.Path("/nonexistent/log")))

    def test_the_bridge_still_writes_these_lines(self):
        w = (ROOT / "companion" / "puffs_watch.py").read_text()
        for s in ('_log("watch: " + msg)', 'log(f"camera alert: {where}: {line}")', 'log(f"watch hit: ', 'log(f"checked: {len(new)} new, {len(picked)} need you, {len(hits)} watch hits, '):
            self.assertIn(s, w)


class Senders(unittest.TestCase):
    """The real tools against a fake Puffs on this Mac: with an alert just up, not one request reaches it."""
    def setUp(self):
        seen = self.seen = []

        class Fake(http.server.BaseHTTPRequestHandler):
            def do_POST(h):
                seen.append(h.rfile.read(int(h.headers.get("Content-Length") or 0)).decode())
                h.send_response(200); h.send_header("Content-Length", "0"); h.end_headers()

            def do_GET(h):
                seen.append(h.path); h.send_error(500)

            def log_message(h, *a):
                pass
        self.srv = http.server.HTTPServer(("127.0.0.1", 0), Fake)
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()
        self.addCleanup(self.srv.server_close); self.addCleanup(self.srv.shutdown)
        self.home = pathlib.Path(tempfile.mkdtemp())
        (self.home / ".config/puffs").mkdir(parents=True)
        (self.home / ".config/puffs/config.json").write_text('{"token": "test"}')
        (self.home / "Library/Logs").mkdir(parents=True)
        self.env = {"PATH": "/usr/bin:/bin", "HOME": str(self.home)}
        self.host = f"127.0.0.1:{self.srv.server_port}"

    def alert(self):
        (self.home / "Library/Logs/puffs-bridge.log").write_text(line(datetime.datetime.now(), "camera alert: a: b"))

    def tool(self, *a):
        return subprocess.run([sys.executable, str(ROOT / "tools" / a[0]), *a[1:], "--host", self.host], capture_output=True, text=True, env=self.env)

    def test_show_one(self):
        self.assertEqual(self.tool("show_one.py", "home").returncode, 0)
        self.assertEqual(self.seen, ["home"])
        self.alert()
        for c in ("home", "awake", "palswipe 1"):
            self.assertEqual(self.tool("show_one.py", c).returncode, 6)
        self.assertEqual(self.seen, ["home"])

    def test_screenshot(self):
        self.alert()
        for extra in ((), ("--via-bridge", "--screen", "home")):
            r = self.tool("puffs_screen.py", str(self.home / "x.png"), *extra)
            self.assertNotEqual(r.returncode, 0)
            self.assertIn("an alert came up", r.stderr)
        self.assertEqual(self.seen, [])

    def test_tear_pass(self):
        sh = str(ROOT / "tools" / "tear_pass.sh")
        self.alert()
        env = dict(self.env, NO_LOG_WAIT="1", NOW_HM="1200", SHOW=f"{sys.executable} {ROOT}/tools/show_one.py --host {self.host}")
        r = subprocess.run(["bash", sh, "--rounds", "1"], capture_output=True, text=True, env=env)
        self.assertEqual((r.returncode, self.seen), (6, []), r.stdout)
        for hm in ("2130", "2359", "0000", "0659"):   # never at night
            r = subprocess.run(["bash", sh, "--rounds", "1"], capture_output=True, text=True, env=dict(env, NOW_HM=hm))
            self.assertEqual((r.returncode, self.seen), (7, []), hm)


if __name__ == "__main__":
    unittest.main()
