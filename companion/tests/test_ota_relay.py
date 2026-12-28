"""Wi-Fi flashing through the bridge (19 Dec): the Mac can't reach the keychain, so the bridge
holds the build (POST /api/ota-relay: Mac only, signed, one slot at most, its own sha256, one at
a time), offers it in /status, serves it in pieces (GET /ota/image), and keeps the keychain's
reports (POST /ota/report) for tools/puffs_ota.py."""
import hashlib
import io
import sys
import threading
import time
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import puffs_away  # noqa: E402
import puffs_ota_relay as R  # noqa: E402

TOKEN = "t" * 24
IMG = b"\xe9" + bytes(range(256)) * 40


def signed(method, path, body):
    h = puffs_away.signed_headers(TOKEN, method, "http://127.0.0.1:8765" + path, body)
    h.pop("X-Puffs-Token", None)
    return h


def post(peer="127.0.0.1", body=IMG, headers=None, path="/api/ota-relay", rfile=None):
    h = {**signed("POST", path, body), "Content-Length": str(len(body))}
    h.update(headers or {})
    return R.stage(peer, path, h, rfile or io.BytesIO(body), TOKEN)


class Stage(unittest.TestCase):
    def setUp(self):
        R._staged.clear()
        R._reports.clear()

    def test_refuses_anyone_but_the_mac(self):
        for peer in ("192.168.1.20", "192.168.1.5", "8.8.8.8", "", "localhost"):
            self.assertEqual(post(peer)[0], 403, peer)
        self.assertEqual(post("::1")[0], 202)
        self.assertEqual(post("127.0.0.1")[0], 202)

    def test_needs_a_fresh_signature_never_the_token(self):
        self.assertEqual(post(headers={"X-Puffs-Auth": "v2 1 abc def"})[0], 401)
        self.assertEqual(post(headers={"X-Puffs-Auth": "", "X-Puffs-Token": TOKEN})[0], 401)
        h = {**signed("POST", "/api/ota-relay", IMG), "Content-Length": str(len(IMG))}
        self.assertEqual(R.stage("127.0.0.1", "/api/ota-relay", h, io.BytesIO(IMG), TOKEN)[0], 202)
        self.assertEqual(R.stage("127.0.0.1", "/api/ota-relay", h, io.BytesIO(IMG), TOKEN)[0], 401)   # used once
        h2 = {**signed("POST", "/api/ota-relay", IMG), "Content-Length": str(len(IMG))}
        self.assertEqual(R.stage("127.0.0.1", "/api/other", h2, io.BytesIO(IMG), TOKEN)[0], 401)

    def test_refuses_more_than_an_app_slot_and_non_images(self):
        h = {**signed("POST", "/api/ota-relay", IMG), "Content-Length": str(R.OTA_SLOT_BYTES + 1)}
        self.assertEqual(R.stage("127.0.0.1", "/api/ota-relay", h, io.BytesIO(b""), TOKEN)[0], 413)
        self.assertEqual(R._staged, {})
        self.assertEqual(R.OTA_SLOT_BYTES, 5 * 1024 * 1024)
        csv = (Path(__file__).resolve().parents[2] / "firmware/partitions.csv").read_text()
        self.assertIn("ota_0,    app,  ota_0,   0x10000,  5M,", csv)
        self.assertEqual(post(body=b"MZ" + IMG)[0], 400)

    def test_sha_is_worked_out_here(self):
        code, out = post(headers={"X-Sha256": "0" * 64})
        self.assertEqual(code, 202)
        self.assertEqual(out["sha256"], hashlib.sha256(IMG).hexdigest())
        self.assertEqual(R.offer(), {"size": len(IMG), "sha256": hashlib.sha256(IMG).hexdigest()})

    def test_one_upload_at_a_time(self):
        gate, inside = threading.Event(), threading.Event()

        class Slow(io.BytesIO):
            def read(self, n=-1):
                inside.set()
                gate.wait(5)
                return super().read(n)

        t = threading.Thread(target=post, kwargs={"rfile": Slow(IMG)})
        t.start()
        inside.wait(5)
        self.assertEqual(post()[0], 409)
        gate.set()
        t.join(5)
        self.assertEqual(post()[0], 202)

    def test_writes_nothing_to_disk(self):
        src = (Path(__file__).resolve().parent.parent / "puffs_ota_relay.py").read_text()
        for w in ("open(", "write_bytes", "write_text", "tempfile", "NamedTemporaryFile", "urlopen"):
            self.assertNotIn(w, src)


class Fetch(unittest.TestCase):
    def setUp(self):
        R._staged.clear()
        R._reports.clear()
        post()

    def test_pieces_put_back_together(self):
        got = b""
        for off in range(0, len(IMG), 4096):
            n = min(4096, len(IMG) - off)
            code, data = R.chunk({"off": [str(off)], "len": [str(n)]})
            self.assertEqual(code, 200)
            got += data
        self.assertEqual(got, IMG)

    def test_bad_ranges(self):
        for off, n in ((-1, 10), (0, 0), (0, R.CHUNK_MAX + 1), (len(IMG) - 5, 10), ("x", 1)):
            self.assertEqual(R.chunk({"off": [str(off)], "len": [str(n)]})[0], 400, (off, n))
        R._staged.clear()
        self.assertEqual(R.chunk({"off": ["0"], "len": ["1"]})[0], 404)

    def test_offered_once_then_reports(self):
        self.assertIsNotNone(R.offer())
        self.assertEqual(R.report(b'{"state":"got","why":"abc, 300 KB/s","ms":9000}')[0], 200)
        self.assertIsNone(R.offer())   # taken: never offered again
        R.report(b'{"state":"good","version":"1994dbc"}')
        code, st = R.status("127.0.0.1", "/api/ota-relay", signed("GET", "/api/ota-relay", False), TOKEN)
        self.assertEqual(code, 200)
        self.assertEqual([r["state"] for r in st["reports"]], ["got", "good"])
        self.assertEqual(st["reports"][0]["ms"], 9000)
        self.assertEqual(R.report(b"not json")[0], 400)
        self.assertEqual(R.report(b"[1]")[0], 400)
        self.assertEqual(R.status("192.168.1.20", "/api/ota-relay", signed("GET", "/api/ota-relay", False), TOKEN)[0], 403)

    def test_in_use_refusal_keeps_its_code(self):   # 26 Dec: 409 "in use: ...", shown by tools/puffs_ota.py
        self.assertIsNotNone(R.offer())
        R.report(b'{"state":"refused","why":"in use: touched 40 s ago","code":409}')
        self.assertIsNone(R.offer())   # turned down: not offered again (the tool stops, no retry)
        st = R.status("127.0.0.1", "/api/ota-relay", signed("GET", "/api/ota-relay", False), TOKEN)[1]
        self.assertEqual((st["reports"][0]["code"], st["reports"][0]["why"]), (409, "in use: touched 40 s ago"))
        R.report(b'{"state":"good","code":"x"}')
        self.assertEqual(R._reports[-1]["code"], 0)

    def test_stale_offer_ends_and_frees(self):
        R._staged["at"] = time.time() - R.STAGE_S - 1
        self.assertIsNone(R.offer())
        self.assertEqual(R._staged, {})
        self.assertEqual(R.chunk({"off": ["0"], "len": ["1"]})[0], 404)

    def test_taken_build_is_no_longer_served(self):
        R.report(b'{"state":"got"}')
        self.assertEqual(R.chunk({"off": ["0"], "len": ["1"]})[0], 404)


class PushNow(unittest.TestCase):
    """27 Dec: "push now" (tools/puffs_ota.py --now): "?now=1" in the signed path; the offer carries "now": true."""

    def setUp(self):
        R._staged.clear()
        R._reports.clear()

    def test_now_rides_on_the_offer(self):
        code, body = post(path="/api/ota-relay?now=1")
        self.assertEqual((code, body["now"]), (202, True))
        self.assertEqual(R.offer(), {"size": len(IMG), "sha256": hashlib.sha256(IMG).hexdigest(), "now": True})

    def test_without_it_no_now(self):
        self.assertEqual(post()[0], 202)
        self.assertNotIn("now", R.offer())
        self.assertEqual(post(path="/api/ota-relay?now=0")[0], 202)
        self.assertNotIn("now", R.offer())

    def test_now_is_signed(self):   # the flag can't be added to a request signed without it
        h = {**signed("POST", "/api/ota-relay", IMG), "Content-Length": str(len(IMG))}
        self.assertEqual(R.stage("127.0.0.1", "/api/ota-relay?now=1", h, io.BytesIO(IMG), TOKEN)[0], 401)

    def test_retrying_keeps_it_offered(self):   # a restart for room: the build is taken right after boot
        post(path="/api/ota-relay?now=1")
        R.report(b'{"state":"retrying","why":"no memory: restarting once, taken right after boot"}')
        self.assertIsNotNone(R.offer())

    def test_the_tool_sets_it(self):
        t = (Path(__file__).resolve().parents[2] / "tools" / "puffs_ota.py").read_text()
        self.assertIn('ap.add_argument("--now", action="store_true"', t)
        self.assertIn('url += "?now=1"', t)
        self.assertIn("st = bridge_call(token, data, timeout=60, now=args.now)", t)
        self.assertIn('elif state == "retrying":', t)


class Away(unittest.TestCase):
    """Funnel traffic reaches the away port from 127.0.0.1: the Mac-only routes never answer there."""

    def test_mac_only_routes_closed_away(self):
        a = (Path(__file__).resolve().parent.parent / "puffs_away.py").read_text()
        self.assertIn("return not home and not away_allowed(method, self.path)", a)
        self.assertEqual(a.count("if self._mac_only("), 2)
        import puffs_away as pa
        for m in ("GET", "POST"):
            self.assertFalse(pa.away_allowed(m, "/api/ota-relay"))


class BodySigned(unittest.TestCase):
    def test_swapped_build_refused(self):
        h = {**signed("POST", "/api/ota-relay", IMG), "Content-Length": str(len(IMG))}
        other = b"\xe9" + bytes(len(IMG) - 1)
        self.assertEqual(R.stage("127.0.0.1", "/api/ota-relay", h, io.BytesIO(other), TOKEN)[0], 401)

    def test_no_digest_refused(self):
        h = {**signed("POST", "/api/ota-relay", IMG), "Content-Length": str(len(IMG))}
        h.pop("X-Puffs-Body")
        self.assertEqual(R.stage("127.0.0.1", "/api/ota-relay", h, io.BytesIO(IMG), TOKEN)[0], 401)

    def test_true_is_not_a_body(self):
        with self.assertRaises(ValueError):
            puffs_away.signed_headers(TOKEN, "POST", "http://x/api/show", True)


class Bridge(unittest.TestCase):
    def test_routes(self):
        b = (Path(__file__).resolve().parent.parent / "puffs_bridge.py").read_text()
        self.assertIn('if self.path.partition("?")[0] == "/api/ota-relay":', b)
        self.assertIn("puffs_ota_relay.stage(self.client_address[0], self.path, self.headers, self.rfile, cfg[\"token\"])", b)
        self.assertIn("puffs_ota_relay.status(self.client_address[0], self.path, self.headers, cfg[\"token\"])", b)
        # the keychain's routes sit behind _authorized (its signed, sealed home link)
        i = b.index('if path == "/ota/image":')
        self.assertLess(b.rindex("if not self._authorized():", 0, i), i)
        j = b.index('if self.path == "/ota/report":')
        self.assertIn("if not self._authorized():", b[j:j + 160])
        self.assertIn('extras["ota"] = puffs_ota_relay.offer()', b)
        self.assertIn('if p.get("id") and p.get("age_s", 999) <= 60:', b)


if __name__ == "__main__":
    unittest.main()
