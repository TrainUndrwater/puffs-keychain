"""Away port: signed and sealed requests only, one use per signature, cut-short
and forged traffic refused, loopback only; and the keychain's C code (seal.c)
agrees with this Python byte for byte."""
import http.client
import http.server
import os
import shlex
import shutil
import subprocess
import sys
import tempfile
import threading
import unittest
from unittest import mock
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_away  # noqa: E402
from puffs_away import Client, SealError  # noqa: E402

KEY = "k" * 43
ROOT = Path(__file__).resolve().parents[2]


class Clock:
    t = 1_765_000_000.0

    def __call__(self):
        return self.t


class GuardTest(unittest.TestCase):
    def setUp(self):
        self.clock = Clock()
        self.g = puffs_away.Guard(KEY, clock=self.clock)
        self.clock.t += 10

    def hdr(self, method="GET", path="/status", dt=0, key=KEY, body=False):
        return Client(key, method, path, body, ts=int(self.clock.t) + dt).header

    def ok(self, *a, **kw):
        return self.g.check(*a, **kw)[0] is not None

    def test_good_once(self):
        h = self.hdr()
        self.assertTrue(self.ok("GET", "/status", h, False))
        self.assertEqual(self.g.check("GET", "/status", h, False)[1], "replayed")

    def test_bound_to_method_path_and_body(self):
        self.assertFalse(self.ok("POST", "/status", self.hdr("GET", "/status"), False))
        self.assertFalse(self.ok("GET", "/partial?s=1", self.hdr("GET", "/partial?s=2"), False))
        self.assertFalse(self.ok("POST", "/ask", self.hdr("POST", "/ask", body=True), False))   # body stripped
        self.assertFalse(self.ok("POST", "/ask", self.hdr("POST", "/ask", body=False), True))   # body added

    def test_wrong_key_old_time_garbage(self):
        self.assertEqual(self.g.check("GET", "/status", self.hdr(key="x" * 43), False)[1], "bad signature")
        self.assertEqual(self.g.check("GET", "/status", self.hdr(dt=-500), False)[1], "clock off")
        self.assertEqual(self.g.check("GET", "/status", None, False)[1], "no signature")
        self.assertEqual(self.g.check("GET", "/status", "test-token-1234567890", False)[1], "no signature")

    def test_signed_before_restart(self):
        old = self.hdr()
        g2 = puffs_away.Guard(KEY, clock=self.clock)   # the bridge restarts: its nonce list is empty
        self.assertEqual(g2.check("GET", "/status", old, False)[1], "signed before the bridge started")
        self.clock.t += 2
        self.assertTrue(g2.check("GET", "/status", self.hdr(), False)[0])

    def test_quiet_after_bad_tries(self):
        for _ in range(puffs_away.MAX_BAD):
            self.g.check("GET", "/status", "nope", False)
        self.assertEqual(self.g.check("GET", "/status", "nope", False)[1], "locked")   # quiet refusal
        self.assertTrue(self.ok("GET", "/status", self.hdr(), False))   # the keychain still gets in
        self.clock.t += puffs_away.LOCKOUT_S + 1
        self.assertEqual(self.g.check("GET", "/status", "nope", False)[1], "no signature")

    def test_short_key_refused(self):
        with self.assertRaises(ValueError):
            puffs_away.Guard("short")
        self.assertIsNone(puffs_away.start({"away_key": "short"}, http.server.BaseHTTPRequestHandler, log=lambda m: None))


class SealTest(unittest.TestCase):
    def pair(self, extra=b""):
        k = os.urandom(32)
        return puffs_away.Sealer(k, extra), puffs_away.Opener(k, extra)

    def test_round_trip_any_split(self):
        data = os.urandom(3 * puffs_away.REC + 123)
        s, o = self.pair()
        sealed = s.all(data)
        out = b"".join(o.feed(sealed[i:i + 777]) for i in range(0, len(sealed), 777))
        self.assertEqual(out, data)
        self.assertTrue(o.complete)

    def test_empty_body_is_one_last_record(self):
        s, o = self.pair()
        sealed = s.all(b"")
        self.assertEqual(len(sealed), 20)
        self.assertEqual(o.feed(sealed), b"")
        self.assertTrue(o.complete)

    def test_changed_reordered_cut_or_extended(self):
        s, o = self.pair()
        a, b = s.record(b"one"), s.record(b"two", True)
        with self.assertRaises(SealError):
            self.pair()[1].feed(a)   # another key
        flipped = bytearray(a)
        flipped[6] ^= 1
        with self.assertRaises(SealError):
            puffs_away.Opener.feed(self._again(o), bytes(flipped))
        with self.assertRaises(SealError):
            self._again(o).feed(b + a)   # out of order
        cut = self._again(o)
        cut.feed(a)
        self.assertFalse(cut.complete)   # the last record never came
        with self.assertRaises(SealError):
            self._again(o).feed(a + b + a)   # more after the last record
        with self.assertRaises(SealError):
            self._again(o).feed(bytes([0]) + (puffs_away.REC + 1).to_bytes(3, "big"))   # oversized

    def _again(self, o):
        fresh = puffs_away.Opener.__new__(puffs_away.Opener)
        fresh.__dict__.update(o.__dict__, _n=0, _buf=bytearray(), complete=False)
        return fresh

    def test_status_is_signed(self):
        c = Client(KEY, "GET", "/status", False)
        ns, sealer = puffs_away.Session(KEY, c.ts, c.nonce).sealer(500)
        sealed = ns + sealer.all(b"it broke")
        self.assertEqual(c.open(500, sealed), b"it broke")
        with self.assertRaises(SealError):
            c.open(200, sealed)   # a 500 dressed up as a 200


class FakeHandler(http.server.BaseHTTPRequestHandler):
    """Same shape as the bridge's Handler: routes call self._authorized(), read
    with _read_body or rfile, and answer with a length, in chunks, or neither."""
    protocol_version = "HTTP/1.1"
    timeout = 5
    heard = []

    def _authorized(self):
        return self.headers.get("X-Puffs-Token") == "home-token-123456"

    def _reply(self, code, body):
        self.send_response(code)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _read_body(self, on_chunk=None):
        if "chunked" not in self.headers.get("Transfer-Encoding", "").lower():
            return self.rfile.read(int(self.headers.get("Content-Length") or 0))
        out = bytearray()
        while True:
            size = int(self.rfile.readline(64).strip(), 16)
            if size == 0:
                self.rfile.readline(4)
                return bytes(out)
            data = self.rfile.read(size)
            out += data
            if on_chunk:
                on_chunk(data)
            self.rfile.readline(4)

    def do_GET(self):
        if not self._authorized():
            return self._reply(401, b"bad token")
        if self.path == "/empty":
            return self._reply(200, b"")
        if self.path == "/until-close":
            self.send_response(200)
            self.send_header("Connection", "close")
            self.end_headers()
            self.close_connection = True
            return self.wfile.write(b"runs until the end")
        self._reply(200, b"the secret status")

    def do_POST(self):
        if not self._authorized():
            return self._reply(401, b"bad token")
        if self.path == "/settings":
            n = int(self.headers.get("Content-Length") or 0)
            return self._reply(200, b"got " + self.rfile.read(n))
        body = self._read_body(on_chunk=lambda d: FakeHandler.heard.append(len(d)))
        if body is None:
            return self._reply(400, b"bad body")
        self.send_response(200)
        self.send_header("Transfer-Encoding", "chunked")
        self.send_header("Connection", "close")
        self.end_headers()
        self.close_connection = True
        for part in (b"you said ", body, os.urandom(0) + b"!" * 9000):
            self.wfile.write(b"%x\r\n%s\r\n" % (len(part), part))
        if self.path != "/ask-broken":
            self.wfile.write(b"0\r\n\r\n")

    def log_message(self, *a):
        pass


class ServerTest(unittest.TestCase):
    def setUp(self):
        self.logs = []
        # the fake handler's own routes, allowed for these tests (the real list: AllowList below)
        for name, extra in (("AWAY_GET", ("/empty", "/until-close", "/api/show")), ("AWAY_POST", ("/ask-broken", "/settings", "/status", "/api/show"))):
            pa = mock.patch.object(puffs_away, name, getattr(puffs_away, name) + extra)
            pa.start()
            self.addCleanup(pa.stop)
        self.srv = puffs_away.start({"away_key": KEY, "away_port": 0}, FakeHandler, log=self.logs.append)
        self.port = self.srv.server_address[1]
        puffs_away.time.sleep(1.1)   # signatures must be newer than the start

    def tearDown(self):
        self.srv.shutdown()
        self.srv.server_close()

    def raw(self, method, path, headers, body=None, chunks=None):
        c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=5)
        if chunks is None:
            c.request(method, path, body=body, headers=headers)
        else:
            c.putrequest(method, path)
            for k, v in headers.items():
                c.putheader(k, v)
            c.putheader("Transfer-Encoding", "chunked")
            c.endheaders()
            for part in chunks:
                c.send(b"%x\r\n%s\r\n" % (len(part), part))
            c.send(b"0\r\n\r\n")
        r = c.getresponse()
        data = r.read()
        c.close()
        return r.status, data, r

    def ask(self, method, path, body=None, chunked=False):
        cl = Client(KEY, method, path, body is not None)
        sealed = cl.sealer.all(body) if body is not None else None
        chunks = [sealed[i:i + 1500] for i in range(0, len(sealed), 1500)] if chunked else None
        status, data, _ = self.raw(method, path, {"X-Puffs-Auth": cl.header}, None if chunked else sealed, chunks)
        return status, cl.open(status, data), data

    def test_home_token_and_plain_requests_refused(self):
        self.assertEqual(self.raw("GET", "/status", {"X-Puffs-Token": "home-token-123456"})[0], 401)
        self.assertEqual(self.raw("GET", "/status", {})[0], 401)

    def test_answers_are_sealed(self):
        status, plain, wire = self.ask("GET", "/status")
        self.assertEqual((status, plain), (200, b"the secret status"))
        self.assertNotIn(b"secret", wire)
        self.assertEqual(self.ask("GET", "/empty")[1], b"")
        self.assertEqual(self.ask("GET", "/until-close")[1], b"runs until the end")

    def test_small_sealed_body(self):
        self.assertEqual(self.ask("POST", "/settings", b'{"every": 15}')[1], b'got {"every": 15}')

    def test_streamed_question_and_chunked_answer(self):
        FakeHandler.heard.clear()
        question = os.urandom(20_000)
        status, plain, wire = self.ask("POST", "/ask", question, chunked=True)
        self.assertEqual(plain, b"you said " + question + b"!" * 9000)
        self.assertGreater(len(FakeHandler.heard), 1)   # plaintext reached the handler as it arrived
        self.assertEqual(sum(FakeHandler.heard), len(question))
        self.assertNotIn(b"you said", wire)

    def test_question_changed_or_cut_short_is_dropped(self):
        cl = Client(KEY, "POST", "/ask", True)
        sealed = bytearray(cl.sealer.all(b"read my mail" * 50))
        sealed[30] ^= 1
        status, data, _ = self.raw("POST", "/ask", {"X-Puffs-Auth": cl.header}, chunks=[bytes(sealed)])
        self.assertEqual((status, cl.open(status, data)), (400, b"bad body"))
        cl = Client(KEY, "POST", "/ask", True)
        whole = cl.sealer.record(b"part one") + cl.sealer.record(b"part two", True)
        status, data, _ = self.raw("POST", "/ask", {"X-Puffs-Auth": cl.header}, chunks=[whole[:28]])
        self.assertEqual(status, 400)
        cl = Client(KEY, "POST", "/settings", True)   # a small body that fails its check never reaches the handler
        status, _, _ = self.raw("POST", "/settings", {"X-Puffs-Auth": cl.header}, b"x" * 40)
        self.assertEqual(status, 401)

    def test_answer_that_breaks_off_is_cut_short(self):
        cl = Client(KEY, "POST", "/ask-broken", True)
        status, data, _ = self.raw("POST", "/ask-broken", {"X-Puffs-Auth": cl.header}, chunks=[cl.sealer.all(b"hi")])
        with self.assertRaises(SealError):
            cl.open(status, data)

    def test_replay_and_mac_only_route(self):
        cl = Client(KEY, "GET", "/status", False)
        self.assertEqual(self.raw("GET", "/status", {"X-Puffs-Auth": cl.header})[0], 200)
        self.assertEqual(self.raw("GET", "/status", {"X-Puffs-Auth": cl.header})[0], 401)
        cl = Client(KEY, "POST", "/task", True)
        self.assertEqual(self.raw("POST", "/task", {"X-Puffs-Auth": cl.header}, cl.sealer.all(b"{}"))[0], 404)

    def test_connection_cap(self):
        import socket
        held = [socket.create_connection(("127.0.0.1", self.port)) for _ in range(puffs_away.MAX_CONNECTIONS)]
        puffs_away.time.sleep(0.3)
        try:
            with self.assertRaises((ConnectionError, http.client.HTTPException, OSError)):
                self.raw("GET", "/status", {"X-Puffs-Auth": Client(KEY, "GET", "/status", False).header})
        finally:
            for s in held:
                s.close()
        puffs_away.time.sleep(0.3)
        self.assertEqual(self.ask("GET", "/status")[0], 200)


class AllowList(unittest.TestCase):
    """Review, 22 Dec: the away port serves only its allow list; every other bridge route is 404 there."""
    def test_matches_the_bridge_lists(self):
        import puffs_bridge as b
        for t in b.MUSIC_GET + b.CAMERA_GET:
            self.assertIn(t, puffs_away.AWAY_GET)
        for t in b.MUSIC_POST + b.CAMERA_POST:
            self.assertIn(t, puffs_away.AWAY_POST)

    def test_mac_only_routes_refused(self):
        for m, p in (("GET", "/ble/next"), ("POST", "/api/screen-pass"), ("GET", "/health"), ("POST", "/task"),
                     ("GET", "/live/kit"), ("GET", "/camera/kit"), ("GET", "/api/ota-relay"), ("POST", "/api/ota-relay"),
                     ("GET", "/ota/image"), ("POST", "/ota/report"), ("GET", "/test/heard"), ("POST", "/test/mock"),
                     ("GET", "/batlog"), ("POST", "/watch/../task"), ("GET", "/anything-new")):
            self.assertFalse(puffs_away.away_allowed(m, p), (m, p))

    def test_every_other_bridge_route_refused(self):
        import re
        src = (Path(puffs_away.__file__).parent / "puffs_bridge.py").read_text()
        routes = set(re.findall(r'"(/[a-z][a-z0-9_/.-]*)"', src))
        allowed = set(puffs_away.AWAY_GET) | set(puffs_away.AWAY_POST)
        for r in routes - allowed:
            if r.startswith("/watch/"):
                continue   # POSTs under /watch/ are the keychain's alert buttons
            self.assertFalse(puffs_away.away_allowed("GET", r) or puffs_away.away_allowed("POST", r), r)


class HomeLinkTest(unittest.TestCase):
    """Audit fix 1: the home port takes the keychain's requests signed and
    sealed with the home key; the plain token only as the settings allow."""
    raw, tearDown = ServerTest.raw, ServerTest.tearDown
    TOKEN = "home-token-123456"
    mode = "both"
    from_lan = False

    def setUp(self):
        self.logs, self.seen, self.clock_off = [], [], []
        H = puffs_away.start_home({"token": self.TOKEN, "home_link": self.mode}, FakeHandler,
                                  self.seen.append, self.clock_off.append, self.logs.append)
        if self.from_lan:   # as if the request came from another device on the Wi-Fi
            class H(H):
                def setup(self):
                    super().setup()
                    self.client_address = ("192.168.1.77", 5000)
        self.srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()
        self.port = self.srv.server_address[1]
        self.key = puffs_away.home_key(self.TOKEN)
        puffs_away.time.sleep(1.1)

    def ask(self, method, path, body=None, chunked=False, ts=None):
        cl = Client(self.key, method, path, body is not None, ts=ts)
        sealed = cl.sealer.all(body) if body is not None else None
        chunks = [sealed[i:i + 1500] for i in range(0, len(sealed), 1500)] if chunked else None
        status, data, _ = self.raw(method, path, {"X-Puffs-Auth": cl.header}, None if chunked else sealed, chunks)
        return status, (cl.open(status, data) if status == 200 else data), data

    def test_sealed_both_ways_and_keychain_remembered(self):
        status, plain, wire = self.ask("GET", "/status")
        self.assertEqual((status, plain), (200, b"the secret status"))
        self.assertNotIn(b"secret", wire)
        status, plain, wire = self.ask("POST", "/settings", b"voice=puffs")
        self.assertEqual(plain, b"got voice=puffs")
        self.assertNotIn(b"puffs", wire)
        status, plain, wire = self.ask("POST", "/ask", b"what is for dinner" * 400, chunked=True)
        self.assertTrue(plain.startswith(b"you said what is for dinner"))
        self.assertNotIn(b"dinner", wire)
        self.assertEqual(len(self.seen), 3)

    def test_plain_token_still_works_until_switched(self):
        status, data, _ = self.raw("GET", "/status", {"X-Puffs-Token": self.TOKEN})
        self.assertEqual((status, data), (200, b"the secret status"))   # plain, as before
        self.assertEqual(self.raw("GET", "/status", {"X-Puffs-Token": "wrong"})[0], 401)
        self.assertEqual(self.raw("GET", "/status", {})[0], 401)

    def test_wrong_key_and_replay_refused(self):
        cl = Client(puffs_away.home_key(self.TOKEN + "x"), "GET", "/status", False)
        self.assertEqual(self.raw("GET", "/status", {"X-Puffs-Auth": cl.header})[0], 401)
        cl = Client(self.key, "GET", "/status", False)
        self.assertEqual(self.raw("GET", "/status", {"X-Puffs-Auth": cl.header})[0], 200)
        self.assertEqual(self.raw("GET", "/status", {"X-Puffs-Auth": cl.header})[0], 401)

    def test_wrong_clock_gets_fixed_not_locked_out(self):
        for _ in range(puffs_away.MAX_BAD + 2):
            self.assertEqual(self.ask("GET", "/status", ts=int(puffs_away.time.time()) - 4000)[0], 401)
        self.assertTrue(self.clock_off)
        self.assertEqual(self.ask("GET", "/status")[0], 200)   # no 15-minute silence


class HomeLinkSealedOnlyTest(HomeLinkTest):
    mode = "sealed"
    from_lan = True

    def test_plain_token_still_works_until_switched(self):   # switched: not from the Wi-Fi any more
        self.assertEqual(self.raw("GET", "/status", {"X-Puffs-Token": self.TOKEN})[0], 401)
        self.assertEqual(self.ask("GET", "/status")[0], 200)

    def test_token_not_sent_to_the_keychain_once_switched(self):
        cfg = Path(tempfile.mkdtemp()) / "config.json"
        try:
            cfg.write_text('{"home_link": "both"}')
            self.assertFalse(puffs_away.token_stays_home(cfg))
            self.assertIn("X-Puffs-Token", puffs_away.signed_headers(self.TOKEN, "GET", "http://puffs.local/api/status"))
            cfg.write_text('{"home_link": "sealed"}')
            self.assertTrue(puffs_away.token_stays_home(cfg))
            h = puffs_away.signed_headers(self.TOKEN, "GET", "http://puffs.local/api/status")
            self.assertEqual(list(h), ["X-Puffs-Auth"])
        finally:
            puffs_away._stays = None


@unittest.skipUnless(shutil.which("gcc"), "needs gcc and mbedTLS headers")
class KeychainCodeTest(unittest.TestCase):
    """firmware/main/seal.c, built for this computer, against the Python above."""
    exe = None

    @classmethod
    def setUpClass(cls):
        out = Path(tempfile.mkdtemp()) / "seal_host_test"
        src = [str(Path(__file__).with_name("seal_host_test.c")), str(ROOT / "firmware/main/seal.c")]
        flags = shlex.split(os.environ.get("CFLAGS", "")) + shlex.split(os.environ.get("LDFLAGS", ""))
        brew = Path("/opt/homebrew/opt/mbedtls")   # Homebrew's mbedTLS, if it's already there
        if brew.is_dir():
            flags += ["-I", str(brew / "include"), "-L", str(brew / "lib")]
        r = subprocess.run(["gcc", "-I", str(ROOT / "firmware/main"), *flags, *src, "-lmbedcrypto", "-o", str(out)],
                           capture_output=True, text=True)
        if r.returncode:
            raise unittest.SkipTest("mbedTLS headers not installed here")
        cls.exe = str(out)

    def run_c(self, *args):
        return subprocess.run([self.exe, *args], capture_output=True, text=True).stdout.split()

    def test_rekey_handover_matches(self):   # the link password swap (22 Dec): Mac masks, keychain unmasks
        cur, new = puffs_away.home_key("0123456789abcdefXYZ"), puffs_away.home_key("a-new-token-0123456789")
        nonce = "0f" * 16
        masked = puffs_away.rekey_mask(cur, nonce, new)
        self.assertNotEqual(masked, new)
        self.assertEqual(self.run_c("rekey", cur, nonce, masked), [new])
        self.assertNotEqual(self.run_c("rekey", cur, "1f" * 16, masked), [new])   # another nonce: another pad
        self.assertEqual(self.run_c("rekey", cur, nonce, masked[:-2]), ["FAIL"])

    def test_home_key_matches(self):
        tok = "0123456789abcdefXYZ"
        self.assertEqual(self.run_c("homekey", tok), [puffs_away.home_key(tok)])
        self.assertEqual(self.run_c("homekey", "short"), ["FAIL"])

    def test_keychain_checks_the_macs_signature(self):
        tok = "0123456789abcdefXYZ"
        key = puffs_away.home_key(tok)
        puffs_away._stays = True
        try:
            h = puffs_away.signed_headers(tok, "POST", "http://puffs.local/api/show?x=1", True)
        finally:
            puffs_away._stays = None
        self.assertNotIn("X-Puffs-Token", h)
        v = h["X-Puffs-Auth"]
        self.assertEqual(self.run_c("verify", key, "POST", "/api/show?x=1", "1", v)[0], "OK")
        self.assertEqual(self.run_c("verify", key, "POST", "/api/show?x=1", "1", v)[1:], v.split()[1:3])
        for args in ((key, "GET", "/api/show?x=1", "1", v), (key, "POST", "/api/show", "1", v),
                     (key, "POST", "/api/show?x=1", "0", v), (puffs_away.home_key(tok + "!"), "POST", "/api/show?x=1", "1", v),
                     (key, "POST", "/api/show?x=1", "1", v[:-1] + ("0" if v[-1] != "0" else "1")),
                     (key, "POST", "/api/show?x=1", "1", v + " "), (key, "POST", "/api/show?x=1", "1", "v2 1 2 3")):
            self.assertEqual(self.run_c("verify", *args), ["FAIL"], args[1:4])

    def test_request_matches(self):
        for body in (None, b"", b"hello", os.urandom(2 * puffs_away.REC + 5)):
            rnd = os.urandom(16).hex()
            cl = Client(KEY, "POST", "/ask?x=1", body is not None, ts=1_765_000_123, nonce=rnd)
            out = self.run_c("req", KEY, "POST", "/ask?x=1", "1765000123", rnd, "-" if body is None else body.hex() or "")
            if body == b"":   # an empty hex string can't be passed; covered by the Python tests
                continue
            self.assertEqual(" ".join(out[:4]), cl.header)
            if body is not None:
                self.assertEqual(out[4], cl.sealer.all(body).hex())
                opener = puffs_away.Session(KEY, cl.ts, cl.nonce).opener()
                self.assertEqual(opener.feed(bytes.fromhex(out[4])), body)

    def test_answer_opens_and_forgeries_fail(self):
        rnd = os.urandom(16).hex()
        for plain in (b"", b"short", os.urandom(3 * puffs_away.REC)):
            ns, sealer = puffs_away.Session(KEY, 1_765_000_123, rnd).sealer(200)
            sealed = ns + sealer.all(plain)
            self.assertEqual(self.run_c("resp", KEY, "1765000123", rnd, "200", sealed.hex()), [plain.hex()] if plain else [])
            self.assertEqual(self.run_c("resp", KEY, "1765000123", rnd, "500", sealed.hex()), ["FAIL"])   # status changed
            bad = bytearray(sealed)
            bad[-1] ^= 1
            self.assertEqual(self.run_c("resp", KEY, "1765000123", rnd, "200", bytes(bad).hex()), ["FAIL"])
            self.assertEqual(self.run_c("resp", KEY, "1765000123", rnd, "200", sealed[:-20].hex() if len(sealed) > 36 else ns.hex()), ["FAIL"])   # cut short
            self.assertEqual(self.run_c("resp", "z" * 43, "1765000123", rnd, "200", sealed.hex()), ["FAIL"])


if __name__ == "__main__":
    unittest.main()
