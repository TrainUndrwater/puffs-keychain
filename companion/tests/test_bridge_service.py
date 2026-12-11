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
        self.assertEqual(p["ProgramArguments"][:3], ["/usr/bin/caffeinate", "-i", "-s"])
        self.assertEqual(p["ProcessType"], "Interactive")   # no App Nap, normal priority
        self.assertTrue(p["RunAtLoad"])
        self.assertEqual(p["KeepAlive"], {"SuccessfulExit": False})   # "already running" exits 0: no restart loop


if __name__ == "__main__":
    unittest.main()
