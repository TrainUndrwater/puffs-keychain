"""The bridge as a background service (owner, 11 Dec 7:22: "Mac took too long",
"Address already in use" tracebacks): one instance only, a /health check, and a
LaunchAgent that keeps it running at normal priority with the Mac awake."""
import json, subprocess, sys, threading, unittest
from http.server import HTTPServer, BaseHTTPRequestHandler
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_bridge

ROOT = Path(__file__).resolve().parents[2]


class SingleInstance(unittest.TestCase):
    def test_a_bridge_answering_health_is_found(self):
        class H(BaseHTTPRequestHandler):
            def do_GET(self):
                self.send_response(200); self.end_headers()
                self.wfile.write(json.dumps({"ok": True, "pid": 4242}).encode())
            def log_message(self, *a): pass
        srv = HTTPServer(("127.0.0.1", 0), H)
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        try:
            self.assertEqual(puffs_bridge.already_running(srv.server_address[1]), 4242)
        finally:
            srv.shutdown()

    def test_nothing_on_the_port(self):
        import socket
        s = socket.socket(); s.bind(("127.0.0.1", 0)); port = s.getsockname()[1]; s.close()
        self.assertIsNone(puffs_bridge.already_running(port))

    def test_main_checks_before_binding(self):
        src = Path(puffs_bridge.__file__).read_text()
        self.assertLess(src.index("pid = already_running(cfg[\"bridge_port\"])"), src.index("srv = HomeOnlyServer("))
        self.assertIn('path == "/health" and self.client_address[0] in ("127.0.0.1", "::1")', src)


class LaunchAgent(unittest.TestCase):
    def test_plist_is_valid_and_keeps_it_awake(self):
        sh = (ROOT / "tools/bridge.sh").read_text()
        body = sh.split("plist() {", 1)[1].split("\n}\n", 1)[0]
        out = subprocess.run(["zsh", "-c", "LABEL=is.puffs.bridge; COMPANION=/c; PY=/p; ERR=/e; plist() {" + body + "\n}; plist"],
                             capture_output=True, text=True, check=True).stdout
        import plistlib
        p = plistlib.loads(out.encode())
        # through osascript: macOS's Local Network check blocked the LaunchAgent's own
        # Python from the speakers and the keychain (owner chose this, 11 Dec 8:59)
        self.assertEqual(p["ProgramArguments"][:2], ["/usr/bin/osascript", "-e"])
        script = p["ProgramArguments"][2]
        self.assertIn("exec /usr/bin/caffeinate -i -s '/p' puffs_bridge.py >> '/e' 2>&1", script)
        self.assertTrue(script.startswith('do shell script "cd \'/c\' && '))
        self.assertEqual(p["ProcessType"], "Interactive")   # no App Nap, normal priority
        self.assertTrue(p["RunAtLoad"])
        # launchd's PATH has no Homebrew: whisper-cli wasn't found and the bridge exited (11 Dec 7:28)
        self.assertTrue(p["EnvironmentVariables"]["PATH"].startswith("/opt/homebrew/bin:"))
        self.assertEqual(p["KeepAlive"], {"SuccessfulExit": False})   # "already running" exits 0: no restart loop


class ICloudVault(unittest.TestCase):
    """Under launchd, an evicted vault file failed with Errno 11 (11 Dec 7:28)."""
    def test_policy_is_set_before_serving(self):
        if sys.platform == "darwin":
            self.assertTrue(puffs_bridge.allow_icloud_downloads())
        src = Path(puffs_bridge.__file__).read_text()
        self.assertLess(src.index("if not allow_icloud_downloads()"), src.index("srv = HomeOnlyServer("))


class ICloudOnlyNotes(unittest.TestCase):
    """An ask never waits on a note that's only in iCloud (11 Dec 7:18: 9 minutes)."""
    def test_dataless_files_are_skipped_and_fetched_later(self):
        import os, tempfile
        from unittest import mock
        import puffs_tools
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "here.md").write_text("snow day")
            (Path(d) / "away.md").write_text("rainbow")
            real = puffs_tools.is_dataless
            fetched = []
            with mock.patch.object(puffs_tools, "is_dataless", lambda st: st.st_size == len("rainbow")), \
                 mock.patch.object(puffs_tools, "fetch_in_background", lambda ps: fetched.extend(ps)):
                n = puffs_tools.NoteIndex.__new__(puffs_tools.NoteIndex)
                n.roots, n.files, n.MAX_FILE = [("", Path(d), [])], {}, 10000
                n._scan()
            self.assertEqual(sorted(n.files), ["here.md"])
            self.assertEqual([p.name for p in fetched], ["away.md"])
            self.assertFalse(real(os.stat(Path(d) / "here.md")))


if __name__ == "__main__":
    unittest.main()


class WarmNotesAtStart(unittest.TestCase):
    """The first ask after a restart spent 3.6 s reading the notes (11 Dec 9:02)."""
    def test_warm_reads_notes_and_an_ask_after_is_fast(self):
        import tempfile, puffs_tools
        with tempfile.TemporaryDirectory() as d:
            Path(d, "pets.md").write_text("Our dog is called Example.")
            idx = puffs_tools.NoteIndex([("", Path(d), [])])
            idx.warm()
            self.assertIn("pets.md", idx.files)
            self.assertGreater(idx.scanned, 0)
            self.assertTrue(idx.snippets("what is the dog called"))

    def test_bridge_starts_the_warm_up(self):
        src = (ROOT / "companion/puffs_bridge.py").read_text()
        self.assertIn('threading.Thread(target=tools.notes.warm, daemon=True, name="notes-warm").start()', src)
