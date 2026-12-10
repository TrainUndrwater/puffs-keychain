"""Away port: signed requests only, one use per nonce, lockout, loopback only."""
import http.client
import http.server
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_away  # noqa: E402

KEY = "k" * 40


class Clock:
    t = 1_765_000_000.0

    def __call__(self):
        return self.t


class GuardTest(unittest.TestCase):
    def setUp(self):
        self.clock = Clock()
        self.g = puffs_away.Guard(KEY, clock=self.clock)

    def hdr(self, method="GET", path="/status", dt=0, nonce=None, key=KEY):
        return puffs_away.header(key, method, path, int(self.clock.t) + dt, nonce)

    def test_good_once(self):
        h = self.hdr()
        self.assertTrue(self.g.check("GET", "/status", h)[0])
        self.assertEqual(self.g.check("GET", "/status", h), (False, "replayed"))

    def test_bound_to_method_and_path(self):
        h = self.hdr("GET", "/status")
        self.assertFalse(self.g.check("POST", "/status", h)[0])
        self.assertFalse(self.g.check("GET", "/partial?s=1", self.hdr("GET", "/partial?s=2"))[0])

    def test_wrong_key_old_time_garbage(self):
        self.assertEqual(self.g.check("GET", "/status", self.hdr(key="x" * 40))[1], "bad signature")
        self.assertEqual(self.g.check("GET", "/status", self.hdr(dt=-500))[1], "clock off")
        self.assertEqual(self.g.check("GET", "/status", None)[1], "no signature")
        self.assertEqual(self.g.check("GET", "/status", "test-token-1234567890")[1], "no signature")

    def test_lockout(self):
        for _ in range(puffs_away.MAX_BAD):
            self.g.check("GET", "/status", "nope")
        self.assertEqual(self.g.check("GET", "/status", "nope")[1], "locked")   # quiet refusal
        self.assertTrue(self.g.check("GET", "/status", self.hdr())[0])   # the keychain still gets in
        self.clock.t += puffs_away.LOCKOUT_S + 1
        self.assertEqual(self.g.check("GET", "/status", "nope")[1], "no signature")

    def test_short_key_refused(self):
        with self.assertRaises(ValueError):
            puffs_away.Guard("short")
        self.assertIsNone(puffs_away.start({"away_key": "short"}, http.server.BaseHTTPRequestHandler, log=lambda m: None))


class FakeHandler(http.server.BaseHTTPRequestHandler):
    """Same shape as the bridge's Handler: routes call self._authorized()."""
    def _authorized(self):
        return self.headers.get("X-Puffs-Token") == "home-token-123456"

    def _reply(self, code, body):
        self.send_response(code)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        self._reply(200 if self._authorized() else 401, b"x")

    def do_POST(self):
        self._reply(200 if self._authorized() else 401, b"x")

    def log_message(self, *a):
        pass


class ServerTest(unittest.TestCase):
    def setUp(self):
        self.srv = puffs_away.start({"away_key": KEY, "away_port": 0}, FakeHandler, log=lambda m: None)
        self.port = self.srv.server_address[1]

    def tearDown(self):
        self.srv.shutdown()
        self.srv.server_close()

    def ask(self, method, path, headers):
        c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=5)
        c.request(method, path, headers=headers)
        return c.getresponse().status

    def test_signed_only(self):
        self.assertEqual(self.ask("GET", "/status", {"X-Puffs-Token": "home-token-123456"}), 401)
        self.assertEqual(self.ask("GET", "/status", {"X-Puffs-Auth": puffs_away.header(KEY, "GET", "/status")}), 200)
        self.assertEqual(self.ask("POST", "/task", {"X-Puffs-Auth": puffs_away.header(KEY, "POST", "/task")}), 404)


if __name__ == "__main__":
    unittest.main()
